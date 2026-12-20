#include "led_fx.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace {

int g_passed = 0;
int g_failed = 0;
const char* g_cur_test = "";
int g_cur_failures = 0;
char g_fail_detail[512];

#define CHECK(cond)                                                         \
  do {                                                                      \
    if (!(cond)) {                                                          \
      if (g_cur_failures == 0) {                                            \
        snprintf(g_fail_detail, sizeof(g_fail_detail), "%s:%d (%s): %s",    \
                 __FILE__, __LINE__, g_cur_test, #cond);                    \
      }                                                                     \
      ++g_cur_failures;                                                     \
    }                                                                       \
  } while (0)

void runTest(const char* name, void (*fn)()) {
  g_cur_test = name;
  g_cur_failures = 0;
  g_fail_detail[0] = '\0';
  fn();
  if (g_cur_failures == 0) {
    printf("PASS %s\n", name);
    ++g_passed;
  } else {
    printf("FAIL %s: %s (failures=%d)\n", name, g_fail_detail, g_cur_failures);
    ++g_failed;
  }
}

#define RUN_TEST(fn) runTest(#fn, fn)

ledfx::Inputs makeInputs(uint32_t nowMs, uint16_t peak, uint16_t bassPeak,
                         bool connected, bool playing, bool muted,
                         uint8_t volume) {
  ledfx::Inputs in;
  in.nowMs = nowMs;
  in.peak = peak;
  in.bassPeak = bassPeak;
  in.connected = connected;
  in.playing = playing;
  in.muted = muted;
  in.volume = volume;
  return in;
}

int rgbSum(const ledfx::Rgb& c) {
  return (int)c.r + (int)c.g + (int)c.b;
}

bool rgbEq(const ledfx::Rgb& a, const ledfx::Rgb& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b;
}

int absDiff(int a, int b) {
  return a > b ? a - b : b - a;
}

bool rgbNear(const ledfx::Rgb& a, const ledfx::Rgb& b, int tol) {
  return absDiff(a.r, b.r) <= tol &&
         absDiff(a.g, b.g) <= tol &&
         absDiff(a.b, b.b) <= tol;
}

ledfx::Rgb makeRgb(uint8_t r, uint8_t g, uint8_t b) {
  ledfx::Rgb c;
  c.r = r;
  c.g = g;
  c.b = b;
  return c;
}

ledfx::Rgb scaleRgb(const ledfx::Rgb& c, int f) {
  ledfx::Rgb out;
  out.r = (uint8_t)((int)c.r * f / 256);
  out.g = (uint8_t)((int)c.g * f / 256);
  out.b = (uint8_t)((int)c.b * f / 256);
  return out;
}

ledfx::Rgb gradientPalette(int i) {
  int r = i * 255 / 7;
  return makeRgb((uint8_t)r, (uint8_t)(255 - r), 0);
}

bool frameEq(const ledfx::Rgb a[ledfx::NUM_LEDS],
             const ledfx::Rgb b[ledfx::NUM_LEDS]) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (!rgbEq(a[i], b[i])) return false;
  }
  return true;
}

bool frameAllZero(const ledfx::Rgb out[ledfx::NUM_LEDS]) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (rgbSum(out[i]) != 0) return false;
  }
  return true;
}

uint32_t testPrng(uint32_t& state) {
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

// ============================================================================
// R1
// ============================================================================

// R1: "Every output pixel has r + g + b <= MAX_PIXEL_SUM (255), in every state and mode."
void test_r1_fuzz_pixel_sum() {
  ledfx::Renderer r(0x12345678u);
  uint32_t rng = 0xCAFEBABEu;
  uint32_t now = 1000u;
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (int frame = 0; frame < 20000; ++frame) {
    uint32_t v = testPrng(rng);
    uint32_t dt = (v % 50u == 0u) ? (1000u + (v % 2000u)) : (v % 41u);
    now += dt;

    uint32_t action = testPrng(rng) % 40u;
    if (action == 0u) {
      r.setMode((int)(testPrng(rng) % 6u) - 1);
    } else if (action == 1u) {
      r.nextMode(now);
    } else if (action == 2u) {
      r.prevMode(now);
    } else if (action == 3u) {
      r.notify(static_cast<ledfx::Event>(testPrng(rng) % 3u), now);
    }

    uint32_t p = testPrng(rng);
    uint32_t bp = testPrng(rng);
    uint32_t flags = testPrng(rng);
    ledfx::Inputs in = makeInputs(
        now,
        (uint16_t)(p & 32767u),
        (uint16_t)(bp & 32767u),
        (flags & 1u) == 0u,
        (flags & 2u) == 0u,
        (flags & 8u) != 0u,
        (uint8_t)(flags >> 8) & 127u);

    r.render(in, out);
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      CHECK(rgbSum(out[i]) <= ledfx::MAX_PIXEL_SUM);
    }
  }
}

// ============================================================================
// R2
// ============================================================================

// R2: "render() writes all NUM_LEDS entries of out[] and never reads them first."
void test_r2_overwrites_garbage_all_modes() {
  ledfx::Renderer r1(42u);
  ledfx::Renderer r2(42u);
  ledfx::Rgb out1[ledfx::NUM_LEDS];
  ledfx::Rgb out2[ledfx::NUM_LEDS];
  uint32_t t = 0u;

  for (int step = 0; step < 60; ++step) {
    memset(out1, 0x00, sizeof(out1));
    memset(out2, 0xA5, sizeof(out2));

    if (step == 5) { r1.notify(ledfx::EVENT_VOLUME, t); r2.notify(ledfx::EVENT_VOLUME, t); }
    if (step == 15) { r1.nextMode(t); r2.nextMode(t); }
    if (step == 25) { r1.setMode(ledfx::MODE_CLASSIC); r2.setMode(ledfx::MODE_CLASSIC); }
    if (step == 35) { r1.setMode(ledfx::MODE_RAINBOW); r2.setMode(ledfx::MODE_RAINBOW); }
    if (step == 45) { r1.setMode(ledfx::MODE_COMET); r2.setMode(ledfx::MODE_COMET); }

    bool conn = step >= 10;
    bool play = step >= 20;
    bool mute = (step >= 12 && step < 15);
    uint16_t pk = (step % 3 == 0) ? 32767u : 0u;
    ledfx::Inputs in = makeInputs(t, pk, pk, conn, play, mute, 90u);

    r1.render(in, out1);
    r2.render(in, out2);
    CHECK(frameEq(out1, out2));
    t += 20u;
  }
}

// ============================================================================
// R3
// ============================================================================

// R3: "two Renderers built with the same seed and given the same calls ... produce identical output."
void test_r3_determinism_same_seed() {
  ledfx::Renderer a(777u);
  ledfx::Renderer b(777u);
  ledfx::Rgb outA[ledfx::NUM_LEDS];
  ledfx::Rgb outB[ledfx::NUM_LEDS];

  a.setMode(ledfx::MODE_COMET);
  b.setMode(ledfx::MODE_COMET);
  for (uint32_t t = 0u; t <= 4000u; t += 20u) {
    if (t == 1500u) { a.prevMode(t); b.prevMode(t); }
    if (t == 3000u) { a.setMode(ledfx::MODE_CLASSIC); b.setMode(ledfx::MODE_CLASSIC); }
    uint16_t bp = (t % 200u == 0u) ? 5000u : 0u;
    ledfx::Inputs in = makeInputs(t, 20000u, bp, true, true, false, 64u);
    a.render(in, outA);
    b.render(in, outB);
    CHECK(frameEq(outA, outB));
  }
}

// R3: "Randomness comes from a xorshift32 generator in the Renderer seeded with seed (seed 0 is replaced by 1)."
void test_r3_seed_zero_equals_one() {
  ledfx::Renderer r0(0u);
  ledfx::Renderer r1(1u);
  ledfx::Rgb out0[ledfx::NUM_LEDS];
  ledfx::Rgb out1[ledfx::NUM_LEDS];

  r0.setMode(ledfx::MODE_CLASSIC);
  r1.setMode(ledfx::MODE_CLASSIC);
  for (uint32_t t = 0u; t <= 3200u; t += 20u) {
    ledfx::Inputs in = makeInputs(t, 32767u, 0u, true, true, false, 64u);
    r0.render(in, out0);
    r1.render(in, out1);
    CHECK(frameEq(out0, out1));
  }

  r0.setMode(ledfx::MODE_COMET);
  r1.setMode(ledfx::MODE_COMET);
  for (uint32_t t = 3220u; t <= 5000u; t += 20u) {
    uint16_t bp = (t % 400u == 0u) ? 8000u : 0u;
    ledfx::Inputs in = makeInputs(t, 0u, bp, true, true, false, 64u);
    r0.render(in, out0);
    r1.render(in, out1);
    CHECK(frameEq(out0, out1));
  }
}

// R3: "Randomness comes from a xorshift32 generator in the Renderer seeded with seed"
void test_r3_different_seeds_diverge() {
  ledfx::Renderer r1(1u);
  ledfx::Renderer r2(99999u);
  r1.setMode(ledfx::MODE_CLASSIC);
  r2.setMode(ledfx::MODE_CLASSIC);

  bool sawDiff = false;
  ledfx::Rgb o1[ledfx::NUM_LEDS];
  ledfx::Rgb o2[ledfx::NUM_LEDS];
  for (uint32_t t = 0u; t <= 6000u; t += 20u) {
    ledfx::Inputs in = makeInputs(t, 32767u, 0u, true, true, false, 64u);
    r1.render(in, o1);
    r2.render(in, o2);
    if (!frameEq(o1, o2)) sawDiff = true;
  }
  CHECK(sawDiff);
}

// ============================================================================
// R4
// ============================================================================

// R4: "Adding the same constant (mod 2^32) to every nowMs passed in (render and notify/nextMode/prevMode) gives identical output, including across the 2^32 wrap."
void test_r4_wrap_invariance() {
  const uint32_t offset = 0xFFFFF000u;
  ledfx::Renderer rA(31415u);
  ledfx::Renderer rB(31415u);
  ledfx::Rgb outA[ledfx::NUM_LEDS];
  ledfx::Rgb outB[ledfx::NUM_LEDS];

  for (uint32_t step = 0u; step < 600u; ++step) {
    uint32_t tA = step * 20u;
    uint32_t tB = tA + offset;

    if (step == 10u) { rA.setMode(ledfx::MODE_GRADIENT); rB.setMode(ledfx::MODE_GRADIENT); }
    if (step == 100u) { rA.nextMode(tA); rB.nextMode(tB); }
    if (step == 200u) { rA.notify(ledfx::EVENT_VOLUME, tA); rB.notify(ledfx::EVENT_VOLUME, tB); }
    if (step == 300u) { rA.nextMode(tA); rB.nextMode(tB); }
    if (step == 420u) { rA.nextMode(tA); rB.nextMode(tB); }
    if (step == 520u) { rA.prevMode(tA); rB.prevMode(tB); }

    uint16_t pk = (step % 25u < 5u) ? 32767u : 0u;
    uint16_t bp = (step % 30u == 0u) ? 10000u : 0u;
    bool conn = step >= 20u;
    bool play = step >= 40u;

    rA.render(makeInputs(tA, pk, bp, conn, play, false, 80u), outA);
    rB.render(makeInputs(tB, pk, bp, conn, play, false, 80u), outB);
    CHECK(frameEq(outA, outB));
  }
}

// ============================================================================
// R5
// ============================================================================

// R5: "The first render after construction has dt = 0."
void test_r5_first_render_dt_zero() {
  ledfx::Renderer r1(1u);
  ledfx::Renderer r2(1u);
  ledfx::Rgb o1[ledfx::NUM_LEDS];
  ledfx::Rgb o2[ledfx::NUM_LEDS];

  r1.render(makeInputs(0u, 0u, 0u, false, false, false, 0u), o1);
  r2.render(makeInputs(50000u, 0u, 0u, false, false, false, 0u), o2);

  CHECK(frameEq(o1, o2));
  CHECK(rgbEq(o1[0], makeRgb(0u, 0u, 120u)));
}

// R5: "dt for a render call is in.nowMs - previous render's in.nowMs (uint32 subtraction), clamped to at most 1000 ms."
void test_r5_dt_clamped_to_1000() {
  ledfx::Renderer r1(1u);
  ledfx::Renderer r2(1u);
  ledfx::Rgb o1[ledfx::NUM_LEDS];
  ledfx::Rgb o2[ledfx::NUM_LEDS];

  r1.render(makeInputs(0u, 0u, 0u, false, false, false, 0u), o1);
  r2.render(makeInputs(0u, 0u, 0u, false, false, false, 0u), o2);

  r1.render(makeInputs(1000u, 0u, 0u, false, false, false, 0u), o1);
  r2.render(makeInputs(5000u, 0u, 0u, false, false, false, 0u), o2);
  CHECK(frameEq(o1, o2));
  CHECK(rgbEq(o1[7], makeRgb(0u, 0u, 120u)));

  // Also verify BREATHE phase clamps dt to 1000 ms
  r1.render(makeInputs(2000u, 0u, 0u, true, false, false, 0u), o1);
  r2.render(makeInputs(9000u, 0u, 0u, true, false, false, 0u), o2);
  CHECK(frameEq(o1, o2));
}

// R5: "All animation state advances by dt on EVERY render call, whatever is displayed (R8), so hidden state never jumps when the display switches between states."
void test_r5_hidden_state_advances() {
  // 1) BREATHE phase advances while in SCANNER (connected=false)
  ledfx::Renderer r1(5u);
  ledfx::Renderer r2(5u);
  ledfx::Rgb o1[ledfx::NUM_LEDS];
  ledfx::Rgb o2[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t < 1000u; t += 20u) {
    r1.render(makeInputs(t, 0u, 0u, false, false, false, 0u), o1);
    r2.render(makeInputs(t, 0u, 0u, true, false, false, 0u), o2);
  }
  r1.render(makeInputs(1000u, 0u, 0u, true, false, false, 0u), o1);
  r2.render(makeInputs(1000u, 0u, 0u, true, false, false, 0u), o2);
  CHECK(frameEq(o1, o2));

  // 2) RAINBOW hueBase & L advance while hidden behind OVERLAY
  ledfx::Renderer r3(5u);
  ledfx::Renderer r4(5u);
  r3.setMode(ledfx::MODE_RAINBOW);
  r4.setMode(ledfx::MODE_RAINBOW);
  r3.notify(ledfx::EVENT_VOLUME, 0u);
  for (uint32_t t = 0u; t < 1200u; t += 20u) {
    r3.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), o1);
    r4.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), o2);
  }
  r3.render(makeInputs(1200u, 32767u, 0u, true, true, false, 64u), o1);
  r4.render(makeInputs(1200u, 32767u, 0u, true, true, false, 64u), o2);
  CHECK(frameEq(o1, o2));
}

// ============================================================================
// R6
// ============================================================================

// R6: "peakToLevel(p): 0 if p == 0; otherwise db = 20*log10(p / 32767), level = (db - FLOOR_DB) / (TOP_DB - FLOOR_DB) * LEVEL_MAX, clamped to 0..LEVEL_MAX, rounded to nearest. (Tests allow +-2.)"
void test_r6_peak_to_level_key_points() {
  CHECK(ledfx::peakToLevel(0u) == 0u);
  CHECK(ledfx::peakToLevel(1u) == 0u);
  CHECK(ledfx::peakToLevel(300u) == 0u);

  uint16_t full = ledfx::peakToLevel(32767u);
  CHECK(full >= ledfx::LEVEL_MAX - 2 && full <= ledfx::LEVEL_MAX);

  uint16_t half = ledfx::peakToLevel(16384u);
  CHECK(absDiff((int)half, 1876) <= 2);

  // -21 dB is halfway between -39 dB and -3 dB: 32767 * 10^(-21/20) = 2920.36
  uint16_t mid = ledfx::peakToLevel(2920u);
  CHECK(absDiff((int)mid, ledfx::LEVEL_MAX / 2) <= 2);

  // -3 dB (TOP_DB): 32767 * 10^(-3/20) = 23197.4 -> 23198
  uint16_t topDb = ledfx::peakToLevel(23198u);
  CHECK(topDb >= ledfx::LEVEL_MAX - 2 && topDb <= ledfx::LEVEL_MAX);
}

// R6: "clamped to 0..LEVEL_MAX"
void test_r6_peak_to_level_monotonic_and_bounds() {
  uint16_t prev = ledfx::peakToLevel(0u);
  CHECK(prev <= ledfx::LEVEL_MAX);

  for (uint16_t p = 1u; p <= 20u; ++p) {
    uint16_t cur = ledfx::peakToLevel(p);
    CHECK(cur <= ledfx::LEVEL_MAX);
    CHECK(cur >= prev);
    prev = cur;
  }
  for (uint32_t p = 100u; p <= 32767u; p += 100u) {
    uint16_t cur = ledfx::peakToLevel((uint16_t)p);
    CHECK(cur <= ledfx::LEVEL_MAX);
    CHECK(cur >= prev);
    prev = cur;
  }
  uint16_t last = ledfx::peakToLevel(32767u);
  CHECK(last <= ledfx::LEVEL_MAX);
  CHECK(last >= prev);
}

// ============================================================================
// R7
// ============================================================================

// R7: "wheel(pos), exactly the original: p = 255 - pos; if p < 85: (255 - p*3, 0, p*3); else if p < 170: p -= 85, (0, p*3, 255 - p*3); else: p -= 170, (p*3, 255 - p*3, 0)."
void test_r7_wheel_exact_cardinals() {
  CHECK(rgbEq(ledfx::wheel(0u), makeRgb(255u, 0u, 0u)));
  CHECK(rgbEq(ledfx::wheel(85u), makeRgb(0u, 255u, 0u)));
  CHECK(rgbEq(ledfx::wheel(170u), makeRgb(0u, 0u, 255u)));
  CHECK(rgbEq(ledfx::wheel(255u), makeRgb(255u, 0u, 0u)));
}

// R7: "wheel(pos), exactly the original..."
void test_r7_wheel_intermediates_and_sum() {
  CHECK(rgbEq(ledfx::wheel(42u), makeRgb(129u, 126u, 0u)));
  CHECK(rgbEq(ledfx::wheel(128u), makeRgb(0u, 126u, 129u)));
  CHECK(rgbEq(ledfx::wheel(213u), makeRgb(129u, 0u, 126u)));

  for (int i = 0; i < 256; ++i) {
    CHECK(rgbSum(ledfx::wheel((uint8_t)i)) == 255);
  }
}

// ============================================================================
// R8
// ============================================================================

// R8: "1. !in.connected -> SCANNER (R9). Audio, mute, mode and overlays are ignored."
void test_r8_precedence_disconnected() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  r.notify(ledfx::EVENT_MODE, 0u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 32767u, false, false, true, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(0u, 0u, 120u)));
  CHECK(rgbEq(out[1], makeRgb(0u, 0u, 20u)));
  for (int i = 2; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
}

// R8: "2. An overlay is active (R11) -> OVERLAY."
void test_r8_precedence_overlay() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_RAINBOW);
  r.notify(ledfx::EVENT_MODE, 0u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(100u, 32767u, 32767u, true, false, true, 127u), out);
  for (int i = 0; i <= ledfx::MODE_RAINBOW; ++i) {
    CHECK(rgbEq(out[i], makeRgb(120u, 0u, 120u)));
  }
  for (int i = ledfx::MODE_RAINBOW + 1; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
}

// R8: "3. in.muted -> MUTED: pixel 0 = (40, 0, 0), all others (0, 0, 0)."
void test_r8_precedence_muted() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 32767u, true, false, true, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(40u, 0u, 0u)));
  for (int i = 1; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
}

// R8: "4. !in.playing -> BREATHE (R10)."
void test_r8_precedence_not_playing() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 32767u, true, false, false, 127u), out);
  r.render(makeInputs(1000u, 32767u, 32767u, true, false, false, 127u), out);
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    CHECK(out[i].r == 0u);
    CHECK(out[i].g == out[i].b);
    CHECK(rgbEq(out[i], out[0]));
  }
  CHECK(out[0].g > 0u);
}

// R8: "5. Otherwise the current mode's effect (R12..R16)."
void test_r8_precedence_active_mode() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), out);
  CHECK(rgbEq(out[0], makeRgb(0u, 255u, 0u)));
  CHECK(rgbEq(out[7], makeRgb(255u, 0u, 0u)));
}

// ============================================================================
// R9
// ============================================================================

// R9: "pos = x < 1 ? x * 7 : (2 - x) * 7; head = (int)(pos + 0.5). Pixel head = (0, 0, 120)..."
void test_r9_scanner_motion_and_period() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];
  ledfx::Rgb t0[ledfx::NUM_LEDS];
  ledfx::Rgb t500[ledfx::NUM_LEDS];

  bool visited0 = false;
  bool visited7 = false;
  for (uint32_t t = 0u; t <= ledfx::SCAN_PERIOD_MS; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, false, false, false, 0u), out);
    if (t == 0u) memcpy(t0, out, sizeof(out));
    if (t == 500u) memcpy(t500, out, sizeof(out));

    int head = -1;
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      if (out[i].b == 120u) head = i;
    }
    CHECK(head >= 0 && head < ledfx::NUM_LEDS);
    if (t < ledfx::SCAN_PERIOD_MS) {
      if (head == 0) visited0 = true;
      if (head == 7) visited7 = true;
    }
    if (t == ledfx::SCAN_PERIOD_MS) {
      CHECK(frameEq(out, t0));
    }
  }
  CHECK(visited0);
  CHECK(visited7);

  for (uint32_t t = ledfx::SCAN_PERIOD_MS + 20u; t <= 2500u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, false, false, false, 0u), out);
  }
  CHECK(frameEq(out, t500));
}

// R9: "Pixel head = (0, 0, 120); pixels at head - 1 and head + 1 (if in range) = (0, 0, 20); all others (0, 0, 0)."
void test_r9_scanner_blue_only_and_halo() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t < ledfx::SCAN_PERIOD_MS; t += 20u) {
    r.render(makeInputs(t, 32767u, 32767u, false, true, true, 127u), out);
    int headCount = 0;
    int head = -1;
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      CHECK(out[i].r == 0u);
      CHECK(out[i].g == 0u);
      if (out[i].b == 120u) {
        ++headCount;
        head = i;
      }
    }
    CHECK(headCount == 1);
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      if (i == head) {
        CHECK(out[i].b == 120u);
      } else if (i == head - 1 || i == head + 1) {
        CHECK(out[i].b == 20u);
      } else {
        CHECK(out[i].b == 0u);
      }
    }
  }
}

// ============================================================================
// R10
// ============================================================================

// R10: "tri = 1 - |2 * phase / BREATHE_PERIOD_MS - 1|; k = (int)(60 * tri + 0.5); every pixel = (0, k, k)."
void test_r10_breathe_equal_cyan_and_range() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  int minK = 255;
  int maxK = -1;
  for (uint32_t t = 0u; t < ledfx::BREATHE_PERIOD_MS; t += 20u) {
    r.render(makeInputs(t, 32767u, 32767u, true, false, false, 127u), out);
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      CHECK(out[i].r == 0u);
      CHECK(out[i].g == out[i].b);
      CHECK(rgbEq(out[i], out[0]));
    }
    int k = (int)out[0].g;
    if (k < minK) minK = k;
    if (k > maxK) maxK = k;
  }
  CHECK(maxK >= 58);
  CHECK(minK <= 2);
}

// R10: "a phase accumulator advances by dt modulo BREATHE_PERIOD_MS (starts at 0)."
void test_r10_breathe_period_and_monotonicity() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];
  ledfx::Rgb t0[ledfx::NUM_LEDS];

  int prevK = 0;
  for (uint32_t t = 0u; t <= ledfx::BREATHE_PERIOD_MS; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, false, false, 0u), out);
    if (t == 0u) memcpy(t0, out, sizeof(out));
    int k = (int)out[0].g;
    if (t > 0u && t <= ledfx::BREATHE_PERIOD_MS / 2u) {
      CHECK(k >= prevK);
    } else if (t > ledfx::BREATHE_PERIOD_MS / 2u) {
      CHECK(k <= prevK);
    }
    if (t == ledfx::BREATHE_PERIOD_MS / 2u) {
      CHECK(k == 60);
    }
    if (t == ledfx::BREATHE_PERIOD_MS) {
      CHECK(frameEq(out, t0));
    }
    prevK = k;
  }
}

// ============================================================================
// R11
// ============================================================================

// R11: "Before the first event there is no overlay, whatever nowMs is."
void test_r11_no_overlay_before_first_event() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(0u, 255u, 0u)));

  r.render(makeInputs(500u, 32767u, 0u, true, true, false, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(0u, 255u, 0u)));

  r.render(makeInputs(1180u, 32767u, 0u, true, true, false, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(0u, 255u, 0u)));
}

// R11: "Otherwise a volume bar: V = in.volume * LEVEL_MAX / 127 (integer); n = V / 256, f = V % 256; pixels i < n = (70, 70, 70)..."
void test_r11_volume_127_and_0() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.notify(ledfx::EVENT_VOLUME, 0u);
  r.render(makeInputs(0u, 0u, 0u, true, true, false, 127u), out);
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(70u, 70u, 70u)));
  }

  r.notify(ledfx::EVENT_VOLUME, 20u);
  r.render(makeInputs(20u, 32767u, 0u, true, true, false, 0u), out);
  CHECK(frameAllZero(out));
}

// R11: "pixel n (if n < NUM_LEDS) = (70, 70, 70) scaled by f/256; others off. The bar uses in.volume at render time."
void test_r11_volume_partial_and_live_update() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.notify(ledfx::EVENT_VOLUME, 100u);
  r.render(makeInputs(100u, 0u, 0u, true, true, false, 64u), out);

  int V = 64 * ledfx::LEVEL_MAX / 127;
  int n = V / 256;
  int f = V % 256;
  ledfx::Rgb expectedPartial = scaleRgb(makeRgb(70u, 70u, 70u), f);
  for (int i = 0; i < n; ++i) {
    CHECK(rgbEq(out[i], makeRgb(70u, 70u, 70u)));
  }
  CHECK(rgbNear(out[n], expectedPartial, 1));
  for (int i = n + 1; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }

  // Update volume at render time without a new notify
  r.render(makeInputs(120u, 0u, 0u, true, true, false, 127u), out);
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(70u, 70u, 70u)));
  }
}

// R11: "EVENT_VOLUME and EVENT_MUTE draw: if in.muted, pixel 0 = (120, 0, 0) and all others off. Otherwise a volume bar..."
void test_r11_mute_overlay_depends_on_muted() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.notify(ledfx::EVENT_MUTE, 0u);
  r.render(makeInputs(0u, 0u, 0u, true, true, true, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(120u, 0u, 0u)));
  for (int i = 1; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }

  r.render(makeInputs(20u, 0u, 0u, true, true, false, 127u), out);
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(70u, 70u, 70u)));
  }
}

// R11: "notify(event, t) and nextMode/prevMode(t) ... record the event and t, replacing any earlier overlay. An overlay is active while in.nowMs - t < OVERLAY_MS (uint32 subtraction)."
void test_r11_overlay_expiry_and_replace() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.notify(ledfx::EVENT_MUTE, 1000u);
  r.render(makeInputs(1000u, 0u, 0u, true, false, true, 0u), out);
  CHECK(rgbEq(out[0], makeRgb(120u, 0u, 0u)));

  r.render(makeInputs(2180u, 0u, 0u, true, false, true, 0u), out);
  CHECK(rgbEq(out[0], makeRgb(120u, 0u, 0u)));

  r.render(makeInputs(2199u, 0u, 0u, true, false, true, 0u), out);
  CHECK(rgbEq(out[0], makeRgb(120u, 0u, 0u)));

  // Expired at exactly 1000 + OVERLAY_MS = 2200 -> falls back to MUTED (40, 0, 0)
  r.render(makeInputs(2200u, 0u, 0u, true, false, true, 0u), out);
  CHECK(rgbEq(out[0], makeRgb(40u, 0u, 0u)));

  // Replacing earlier overlay extends expiry
  r.notify(ledfx::EVENT_MUTE, 3000u);
  r.render(makeInputs(3000u, 0u, 0u, true, true, true, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(120u, 0u, 0u)));

  r.notify(ledfx::EVENT_VOLUME, 3500u);
  r.render(makeInputs(4400u, 0u, 0u, true, true, false, 127u), out);
  CHECK(rgbEq(out[0], makeRgb(70u, 70u, 70u)));

  r.render(makeInputs(4700u, 0u, 0u, true, true, false, 127u), out);
  CHECK(frameAllZero(out));
}

// R11 / Interface: "EVENT_MODE draws pixels 0..mode() = (120, 0, 120), others off." and "nextMode/prevMode: wraps; starts an EVENT_MODE overlay"
void test_r11_mode_overlay_and_wraps() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  const ledfx::Mode expectedNext[4] = {
      ledfx::MODE_CLASSIC, ledfx::MODE_RAINBOW, ledfx::MODE_COMET, ledfx::MODE_GRADIENT};
  uint32_t t = 0u;
  for (int step = 0; step < 4; ++step) {
    t += 2000u;
    r.nextMode(t);
    CHECK(r.mode() == expectedNext[step]);
    r.render(makeInputs(t, 0u, 0u, true, true, false, 0u), out);
    for (int i = 0; i <= (int)expectedNext[step]; ++i) {
      CHECK(rgbEq(out[i], makeRgb(120u, 0u, 120u)));
    }
    for (int i = (int)expectedNext[step] + 1; i < ledfx::NUM_LEDS; ++i) {
      CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
    }
  }

  const ledfx::Mode expectedPrev[4] = {
      ledfx::MODE_COMET, ledfx::MODE_RAINBOW, ledfx::MODE_CLASSIC, ledfx::MODE_GRADIENT};
  for (int step = 0; step < 4; ++step) {
    t += 2000u;
    r.prevMode(t);
    CHECK(r.mode() == expectedPrev[step]);
    r.render(makeInputs(t, 0u, 0u, true, true, false, 0u), out);
    for (int i = 0; i <= (int)expectedPrev[step]; ++i) {
      CHECK(rgbEq(out[i], makeRgb(120u, 0u, 120u)));
    }
    for (int i = (int)expectedPrev[step] + 1; i < ledfx::NUM_LEDS; ++i) {
      CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
    }
  }
}

// Interface: "void setMode(int mode); // out of range -> MODE_GRADIENT; no overlay"
void test_r11_set_mode_no_overlay_and_clamp() {
  ledfx::Renderer r(1u);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.setMode(ledfx::MODE_COMET);
  CHECK(r.mode() == ledfx::MODE_COMET);
  r.render(makeInputs(0u, 0u, 0u, true, true, false, 0u), out);
  CHECK(frameAllZero(out));

  r.setMode(-1);
  CHECK(r.mode() == ledfx::MODE_GRADIENT);
  r.render(makeInputs(20u, 0u, 0u, true, true, false, 0u), out);
  CHECK(frameAllZero(out));

  r.setMode(ledfx::MODE_CLASSIC);
  CHECK(r.mode() == ledfx::MODE_CLASSIC);

  r.setMode(ledfx::MODE_COUNT);
  CHECK(r.mode() == ledfx::MODE_GRADIENT);

  r.setMode(99);
  CHECK(r.mode() == ledfx::MODE_GRADIENT);
}

// ============================================================================
// R12 / R13
// ============================================================================

// R12 / R13: "Palette: P[i] = (r, 255 - r, 0) with r = i * 255 / 7 (integer)..."
void test_r12_r13_gradient_full_scale_palette() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t <= 100u; t += 20u) {
    r.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), out);
  }
  for (int i = 0; i < ledfx::NUM_LEDS - 1; ++i) {
    CHECK(rgbEq(out[i], gradientPalette(i)));
  }
  CHECK(rgbNear(out[7], gradientPalette(7), 2));
}

// R12 / R13: "L = max(T, L - FALL_PX_PER_S * 256 * dt / 1000)... else if now - holdStart >= PEAK_HOLD_MS, K drops by 1 every PEAK_FALL_MS... If K > top, pixel K = (85, 85, 85)."
void test_r12_r13_silence_after_full() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), out);

  for (uint32_t t = 20u; t <= 400u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  for (int i = 0; i < 7; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
  CHECK(rgbEq(out[7], makeRgb(85u, 85u, 85u)));

  for (uint32_t t = 420u; t <= 540u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  r.render(makeInputs(550u, 0u, 0u, true, true, false, 64u), out);
  for (int i = 0; i < 7; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
  CHECK(rgbEq(out[7], makeRgb(85u, 85u, 85u)));

  r.render(makeInputs(560u, 0u, 0u, true, true, false, 64u), out);
  for (uint32_t t = 580u; t <= 1400u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  CHECK(frameAllZero(out));
}

// R12 / R13: "If T >= L then L = T" and "Pixels i < n = P[i]; pixel n (if n < 8) = P[n] scaled by f/256; others off."
void test_r12_r13_partial_level_and_instant_attack() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  // Start at 0
  r.render(makeInputs(0u, 0u, 0u, true, true, false, 64u), out);
  CHECK(frameAllZero(out));

  // Instant attack to -21 dB (peak = 2920 -> L ~ 1024, n = 4)
  r.render(makeInputs(20u, 2920u, 0u, true, true, false, 64u), out);
  for (int i = 0; i < 3; ++i) {
    CHECK(rgbEq(out[i], gradientPalette(i)));
  }
  CHECK(rgbSum(out[3]) > 0);
  for (int i = 5; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }

  // Instant attack to full scale in 1 frame
  r.render(makeInputs(40u, 32767u, 0u, true, true, false, 64u), out);
  for (int i = 0; i < ledfx::NUM_LEDS - 1; ++i) {
    CHECK(rgbEq(out[i], gradientPalette(i)));
  }
  CHECK(rgbNear(out[7], gradientPalette(7), 2));
}

// R13: "if top >= K then K = top and holdStart = now"
void test_r13_peak_hold_resets_on_new_peak() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_GRADIENT);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), out);
  for (uint32_t t = 20u; t <= 480u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  CHECK(rgbEq(out[7], makeRgb(85u, 85u, 85u)));

  // Refresh peak at t = 500 -> holdStart resets to 500
  r.render(makeInputs(500u, 32767u, 0u, true, true, false, 64u), out);
  for (uint32_t t = 520u; t <= 1040u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  for (int i = 0; i < 7; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
  CHECK(rgbEq(out[7], makeRgb(85u, 85u, 85u)));

  for (uint32_t t = 1060u; t <= 1900u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  CHECK(frameAllZero(out));
}

// ============================================================================
// R14
// ============================================================================

// R14: "n = (L + 128) / 256 pixels from the bottom are lit in one colour C, others off."
void test_r14_classic_lit_pixels_share_colour() {
  ledfx::Renderer r(11u);
  r.setMode(ledfx::MODE_CLASSIC);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 2920u, 0u, true, true, false, 64u), out);
  CHECK(rgbSum(out[0]) == 255);
  for (int i = 1; i < 4; ++i) {
    CHECK(rgbEq(out[i], out[0]));
  }
  for (int i = 4; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
}

// R14: "The first render picks C; a new C is picked when CLASSIC_COLOR_MS or more have passed since the last pick (time measured by accumulating dt)."
void test_r14_classic_colour_constant_in_window() {
  ledfx::Renderer r(22u);
  r.setMode(ledfx::MODE_CLASSIC);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), out);
  ledfx::Rgb win1 = out[0];
  for (uint32_t t = 20u; t < ledfx::CLASSIC_COLOR_MS; t += 20u) {
    r.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), out);
    CHECK(rgbEq(out[0], win1));
  }

  r.render(makeInputs(ledfx::CLASSIC_COLOR_MS, 32767u, 0u, true, true, false, 64u), out);
  ledfx::Rgb win2 = out[0];
  for (uint32_t t = ledfx::CLASSIC_COLOR_MS + 20u; t < 2u * ledfx::CLASSIC_COLOR_MS; t += 20u) {
    r.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), out);
    CHECK(rgbEq(out[0], win2));
  }
}

// R14: "C = wheel(random byte)... a new C is picked when CLASSIC_COLOR_MS or more have passed"
void test_r14_classic_multiple_colours_over_10s() {
  const uint32_t seeds[3] = {1u, 42u, 999u};
  for (int s = 0; s < 3; ++s) {
    ledfx::Renderer r(seeds[s]);
    r.setMode(ledfx::MODE_CLASSIC);
    ledfx::Rgb out[ledfx::NUM_LEDS];
    ledfx::Rgb first = makeRgb(0u, 0u, 0u);
    int distinct = 0;

    for (uint32_t t = 0u; t <= 10000u; t += 20u) {
      r.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), out);
      if (t == 0u) {
        first = out[0];
        distinct = 1;
      } else if (!rgbEq(out[0], first)) {
        distinct = 2;
      }
    }
    CHECK(distinct >= 2);
  }
}

// R14: "n = (L + 128) / 256 pixels from the bottom are lit in one colour C, others off."
void test_r14_classic_half_level_rounding() {
  struct Case { uint16_t peak; int expectedN; };
  const Case cases[7] = {
      {0u, 0},
      {458u, 0},   // L ~ 109 < 128
      {500u, 1},   // L ~ 152 > 128
      {759u, 1},   // L ~ 358 < 384
      {843u, 2},   // L ~ 410 > 384
      {3938u, 5},  // L ~ 1172 > 1152
      {32767u, 8}  // L = 2048
  };

  for (int c = 0; c < 7; ++c) {
    ledfx::Renderer r(7u);
    r.setMode(ledfx::MODE_CLASSIC);
    ledfx::Rgb out[ledfx::NUM_LEDS];
    r.render(makeInputs(0u, cases[c].peak, 0u, true, true, false, 64u), out);

    for (int i = 0; i < cases[c].expectedN; ++i) {
      CHECK(rgbSum(out[i]) == 255);
      CHECK(rgbEq(out[i], out[0]));
    }
    for (int i = cases[c].expectedN; i < ledfx::NUM_LEDS; ++i) {
      CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
    }
  }
}

// ============================================================================
// R15
// ============================================================================

// R15: "RAINBOW. B = L * 255 / LEVEL_MAX. Pixel i = wheel((hueBase + i * 32) & 255) scaled by B / 256"
void test_r15_rainbow_full_scale_distinct_colours() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_RAINBOW);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), out);
  int distinct = 0;
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbSum(out[i]) >= 250);
    bool seenBefore = false;
    for (int j = 0; j < i; ++j) {
      if (rgbEq(out[i], out[j])) seenBefore = true;
    }
    if (!seenBefore) ++distinct;
  }
  CHECK(distinct >= 4);
}

// R12 / R15: "RAINBOW. B = L * 255 / LEVEL_MAX." and "L = max(T, L - FALL_PX_PER_S * 256 * dt / 1000)"
void test_r15_rainbow_dark_within_1s() {
  ledfx::Renderer r(1u);
  r.setMode(ledfx::MODE_RAINBOW);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), out);
  for (uint32_t t = 20u; t <= 1000u; t += 20u) {
    r.render(makeInputs(t, 0u, 0u, true, true, false, 64u), out);
  }
  CHECK(frameAllZero(out));
}

// R15: "B = L * 255 / LEVEL_MAX... hueBase (a float, starts at 0) advances each render by (64 + 192 * L / LEVEL_MAX) * dt / 1000 hue units, modulo 256."
void test_r15_rainbow_scrolls_and_scales_brightness() {
  ledfx::Renderer rFull(1u);
  ledfx::Renderer rMid(1u);
  rFull.setMode(ledfx::MODE_RAINBOW);
  rMid.setMode(ledfx::MODE_RAINBOW);

  ledfx::Rgb outFull[ledfx::NUM_LEDS];
  ledfx::Rgb outMid[ledfx::NUM_LEDS];

  rFull.render(makeInputs(0u, 32767u, 0u, true, true, false, 64u), outFull);
  rMid.render(makeInputs(0u, 2920u, 0u, true, true, false, 64u), outMid);

  int sumFull = 0;
  int sumMid = 0;
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    sumFull += rgbSum(outFull[i]);
    sumMid += rgbSum(outMid[i]);
  }
  CHECK(sumFull > sumMid + 400);
  CHECK(sumMid > 400);

  ledfx::Rgb first0 = outFull[0];
  bool changed = false;
  for (uint32_t t = 20u; t <= 300u; t += 20u) {
    rFull.render(makeInputs(t, 32767u, 0u, true, true, false, 64u), outFull);
    if (!rgbEq(outFull[0], first0)) changed = true;
  }
  CHECK(changed);
}

// ============================================================================
// R16
// ============================================================================

// R16: "Every live comet moves pos += COMET_SPEED_PX_PER_S * dt / 1000.0 (float); a comet with pos - 3 > NUM_LEDS - 1 is removed."
void test_r16_comet_single_impulse_motion_and_expiry() {
  ledfx::Renderer r(3u);
  r.setMode(ledfx::MODE_COMET);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  int prevBrightest = -1;
  int idxAt300 = -1;
  for (uint32_t t = 0u; t <= 700u; t += 20u) {
    uint16_t bp = (t == 0u) ? 5000u : 0u;
    r.render(makeInputs(t, 0u, bp, true, true, false, 64u), out);

    int best = -1;
    int bestSum = 0;
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      int s = rgbSum(out[i]);
      if (s > bestSum) {
        bestSum = s;
        best = i;
      }
    }
    if (t <= 300u) {
      CHECK(best >= 0);
      CHECK(best >= prevBrightest);
      prevBrightest = best;
    }
    if (t == 300u) idxAt300 = best;
    if (t == 700u) CHECK(frameAllZero(out));
  }
  CHECK(idxAt300 >= 5);
}

// R16: "For each comet and k = 0..3: idx = (int)floor(pos) - k; if 0 <= idx < 8, its colour scaled by (256 >> k)/256 ... is merged into pixel idx"
void test_r16_comet_tail_brightness_order() {
  ledfx::Renderer r(9u);
  r.setMode(ledfx::MODE_COMET);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t <= 160u; t += 20u) {
    uint16_t bp = (t == 0u) ? 5000u : 0u;
    r.render(makeInputs(t, 0u, bp, true, true, false, 64u), out);
  }
  // At t = 160 ms, pos = 3.2 -> floor(pos) = 3
  CHECK(rgbSum(out[3]) > rgbSum(out[2]));
  CHECK(rgbSum(out[2]) > rgbSum(out[1]));
  CHECK(rgbSum(out[1]) > rgbSum(out[0]));
  CHECK(rgbSum(out[0]) > 0);
  for (int i = 4; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], makeRgb(0u, 0u, 0u)));
  }
}

// R16: "beat = in.bassPeak >= BEAT_MIN and in.bassPeak > avg * BEAT_RATIO ... avg += (in.bassPeak - avg) * min(1, dt / BEAT_AVG_MS)."
void test_r16_comet_steady_bass_fades_out() {
  ledfx::Renderer r(4u);
  r.setMode(ledfx::MODE_COMET);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.render(makeInputs(0u, 0u, 3000u, true, true, false, 64u), out);
  CHECK(rgbSum(out[0]) > 0);

  for (uint32_t t = 20u; t <= 4000u; t += 20u) {
    r.render(makeInputs(t, 0u, 3000u, true, true, false, 64u), out);
    if (t >= 3500u) {
      CHECK(frameAllZero(out));
    }
  }
}

// R16: "beat = in.bassPeak >= BEAT_MIN ..."
void test_r16_comet_beat_min_boundary() {
  ledfx::Renderer rLow(5u);
  rLow.setMode(ledfx::MODE_COMET);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t <= 2000u; t += 20u) {
    rLow.render(makeInputs(t, 0u, ledfx::BEAT_MIN - 1u, true, true, false, 64u), out);
    CHECK(frameAllZero(out));
  }

  ledfx::Renderer rMin(5u);
  rMin.setMode(ledfx::MODE_COMET);
  rMin.render(makeInputs(0u, 0u, ledfx::BEAT_MIN, true, true, false, 64u), out);
  CHECK(rgbSum(out[0]) >= 250);
}

// R16: "... and (no beat yet or time since the last beat >= BEAT_GAP_MS)."
void test_r16_comet_gap_rule() {
  // Spike at t = 100 ms (< BEAT_GAP_MS = 150 ms) must not spawn a comet
  ledfx::Renderer rBlocked(13u);
  rBlocked.setMode(ledfx::MODE_COMET);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t <= 220u; t += 20u) {
    uint16_t bp = 0u;
    if (t == 0u) bp = 2000u;
    else if (t == 100u) bp = 32767u;
    rBlocked.render(makeInputs(t, 0u, bp, true, true, false, 64u), out);
  }
  // At t = 220 ms, comet 1 is at pos 4.4 (tail covers 1..4), so pixel 0 must be dark (director: moved from 200 ms, where pos = 10 x 0.4f sits on a float boundary)
  CHECK(rgbEq(out[0], makeRgb(0u, 0u, 0u)));

  // Spike at t = 160 ms (>= BEAT_GAP_MS) must spawn a second comet
  ledfx::Renderer rAllowed(13u);
  rAllowed.setMode(ledfx::MODE_COMET);
  for (uint32_t t = 0u; t <= 200u; t += 20u) {
    uint16_t bp = 0u;
    if (t == 0u) bp = 2000u;
    else if (t == 160u) bp = 32767u;
    rAllowed.render(makeInputs(t, 0u, bp, true, true, false, 64u), out);
  }
  // At t = 200 ms, comet 2 (spawned at 160) is at pos 0.8 -> pixel 0 is lit
  CHECK(rgbSum(out[0]) >= 250);
}

// R16 / R1: "in.bassPeak > avg * BEAT_RATIO ... Afterwards, any pixel with r+g+b > 255 is scaled down to meet R1."
void test_r16_comet_beat_ratio_and_overlap_r1() {
  ledfx::Renderer r(21u);
  r.setMode(ledfx::MODE_COMET);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  for (uint32_t t = 0u; t <= 2000u; t += 20u) {
    r.render(makeInputs(t, 0u, 2000u, true, true, false, 64u), out);
  }
  CHECK(frameAllZero(out));

  // Bass jump > avg * 1.5 triggers a new comet
  r.render(makeInputs(2020u, 0u, 10000u, true, true, false, 64u), out);
  CHECK(rgbSum(out[0]) >= 250);

  // Overlapping comets never exceed MAX_PIXEL_SUM
  ledfx::Renderer rOverlap(77u);
  rOverlap.setMode(ledfx::MODE_COMET);
  for (uint32_t t = 0u; t <= 600u; t += 20u) {
    uint16_t bp = 0u;
    if (t == 0u) bp = 2000u;
    else if (t == 160u) bp = 10000u;
    else if (t == 320u) bp = 32767u;
    rOverlap.render(makeInputs(t, 0u, bp, true, true, false, 64u), out);
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      CHECK(rgbSum(out[i]) <= ledfx::MAX_PIXEL_SUM);
    }
  }
}

}  // namespace

int main() {
  RUN_TEST(test_r1_fuzz_pixel_sum);
  RUN_TEST(test_r2_overwrites_garbage_all_modes);
  RUN_TEST(test_r3_determinism_same_seed);
  RUN_TEST(test_r3_seed_zero_equals_one);
  RUN_TEST(test_r3_different_seeds_diverge);
  RUN_TEST(test_r4_wrap_invariance);
  RUN_TEST(test_r5_first_render_dt_zero);
  RUN_TEST(test_r5_dt_clamped_to_1000);
  RUN_TEST(test_r5_hidden_state_advances);
  RUN_TEST(test_r6_peak_to_level_key_points);
  RUN_TEST(test_r6_peak_to_level_monotonic_and_bounds);
  RUN_TEST(test_r7_wheel_exact_cardinals);
  RUN_TEST(test_r7_wheel_intermediates_and_sum);
  RUN_TEST(test_r8_precedence_disconnected);
  RUN_TEST(test_r8_precedence_overlay);
  RUN_TEST(test_r8_precedence_muted);
  RUN_TEST(test_r8_precedence_not_playing);
  RUN_TEST(test_r8_precedence_active_mode);
  RUN_TEST(test_r9_scanner_motion_and_period);
  RUN_TEST(test_r9_scanner_blue_only_and_halo);
  RUN_TEST(test_r10_breathe_equal_cyan_and_range);
  RUN_TEST(test_r10_breathe_period_and_monotonicity);
  RUN_TEST(test_r11_no_overlay_before_first_event);
  RUN_TEST(test_r11_volume_127_and_0);
  RUN_TEST(test_r11_volume_partial_and_live_update);
  RUN_TEST(test_r11_mute_overlay_depends_on_muted);
  RUN_TEST(test_r11_overlay_expiry_and_replace);
  RUN_TEST(test_r11_mode_overlay_and_wraps);
  RUN_TEST(test_r11_set_mode_no_overlay_and_clamp);
  RUN_TEST(test_r12_r13_gradient_full_scale_palette);
  RUN_TEST(test_r12_r13_silence_after_full);
  RUN_TEST(test_r12_r13_partial_level_and_instant_attack);
  RUN_TEST(test_r13_peak_hold_resets_on_new_peak);
  RUN_TEST(test_r14_classic_lit_pixels_share_colour);
  RUN_TEST(test_r14_classic_colour_constant_in_window);
  RUN_TEST(test_r14_classic_multiple_colours_over_10s);
  RUN_TEST(test_r14_classic_half_level_rounding);
  RUN_TEST(test_r15_rainbow_full_scale_distinct_colours);
  RUN_TEST(test_r15_rainbow_dark_within_1s);
  RUN_TEST(test_r15_rainbow_scrolls_and_scales_brightness);
  RUN_TEST(test_r16_comet_single_impulse_motion_and_expiry);
  RUN_TEST(test_r16_comet_tail_brightness_order);
  RUN_TEST(test_r16_comet_steady_bass_fades_out);
  RUN_TEST(test_r16_comet_beat_min_boundary);
  RUN_TEST(test_r16_comet_gap_rule);
  RUN_TEST(test_r16_comet_beat_ratio_and_overlap_r1);

  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed > 0 ? 1 : 0;
}
