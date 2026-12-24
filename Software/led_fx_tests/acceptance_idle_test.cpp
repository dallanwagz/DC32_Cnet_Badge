// acceptance_idle_test.cpp
// Acceptance tests for SPEC-IDLE.md, written from the spec (not the code) by GPT-6.1 (codex), 2026-12-22.
// Build:
// clang++ -std=c++11 -I../DC32_Cnet_Badge acceptance_idle_test.cpp \
//   ../DC32_Cnet_Badge/led_fx.cpp ../DC32_Cnet_Badge/badge_settings.cpp
//
// Expected bytes and fixed animation frames below are hand-derived from the
// specifications. No implementation-specific RNG sequence is assumed.

#include "led_fx.h"
#include "badge_settings.h"
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace {

int g_passed = 0;
int g_failed = 0;
const char *g_testName = NULL;
bool g_testFailed = false;
char g_failDetail[512];

void beginTest(const char *name) {
  g_testName = name;
  g_testFailed = false;
  g_failDetail[0] = '\0';
}

void recordFail(const char *file, int line, const char *expr) {
  if (!g_testFailed) {
    g_testFailed = true;
    snprintf(g_failDetail, sizeof(g_failDetail), "%s:%d: %s",
             file, line, expr);
  }
}

#define CHECK(cond) \
  do { \
    if (!(cond)) recordFail(__FILE__, __LINE__, #cond); \
  } while (0)

void endTest() {
  if (g_testFailed) {
    ++g_failed;
    printf("FAIL %s: %s\n", g_testName, g_failDetail);
  } else {
    ++g_passed;
    printf("PASS %s\n", g_testName);
  }
}

const ledfx::Rgb BLACK = {0, 0, 0};

// R7, evaluated by hand for positions 0,32,...,224.
const ledfx::Rgb RAINBOW_0[8] = {
  {255, 0, 0}, {159, 96, 0}, {63, 192, 0}, {0, 222, 33},
  {0, 126, 129}, {0, 30, 225}, {66, 0, 189}, {162, 0, 93}
};

// R7, evaluated by hand for positions 1,33,...,225.
const ledfx::Rgb RAINBOW_16[8] = {
  {252, 3, 0}, {156, 99, 0}, {60, 195, 0}, {0, 219, 36},
  {0, 123, 132}, {0, 27, 228}, {69, 0, 186}, {165, 0, 90}
};

// E4: C(0..3) use positions 21,106,191,20.
// For k=3: 85*3+21=276, and 276 modulo 256 is 20.
const ledfx::Rgb WIPE_C[4] = {
  {192, 63, 0}, {0, 192, 63}, {63, 0, 192}, {195, 60, 0}
};

const ledfx::Rgb GRADIENT_FULL[8] = {
  {0, 255, 0}, {36, 219, 0}, {72, 183, 0}, {109, 146, 0},
  {145, 110, 0}, {182, 73, 0}, {218, 37, 0}, {255, 0, 0}
};

bool rgbEq(const ledfx::Rgb &a, const ledfx::Rgb &b) {
  return a.r == b.r && a.g == b.g && a.b == b.b;
}

bool frameEq(const ledfx::Rgb *a, const ledfx::Rgb *b) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (!rgbEq(a[i], b[i])) return false;
  }
  return true;
}

bool allPixelsEq(const ledfx::Rgb *out, const ledfx::Rgb &c) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (!rgbEq(out[i], c)) return false;
  }
  return true;
}

bool checkR1(const ledfx::Rgb *out) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (int(out[i].r) + int(out[i].g) + int(out[i].b) > 255)
      return false;
  }
  return true;
}

bool configEq(const ledfx::Config &a, const ledfx::Config &b) {
  return a.brightness == b.brightness &&
         a.fallPxPerS == b.fallPxPerS &&
         a.peakHoldMs == b.peakHoldMs &&
         a.cometPxPerS == b.cometPxPerS &&
         a.beatRatioX10 == b.beatRatioX10 &&
         a.classicColorMs == b.classicColorMs &&
         a.idleAnim == b.idleAnim &&
         a.idleSpeedX10 == b.idleSpeedX10 &&
         a.idleCycleMin == b.idleCycleMin &&
         a.idleBrightness == b.idleBrightness;
}

ledfx::Inputs input(uint32_t now, bool connected = false,
                    bool playing = false, bool muted = false,
                    uint16_t peak = 0, uint8_t volume = 127) {
  ledfx::Inputs in;
  in.nowMs = now;
  in.peak = peak;
  in.bassPeak = 0;
  in.connected = connected;
  in.playing = playing;
  in.muted = muted;
  in.volume = volume;
  return in;
}

ledfx::Config idleConfig(int anim, int speed = 10) {
  ledfx::Config c = ledfx::defaultConfig();
  c.idleAnim = static_cast<uint8_t>(anim);
  c.idleSpeedX10 = static_cast<uint8_t>(speed);
  c.idleBrightness = 255;
  c.brightness = 255;
  return c;
}

// Only a call driver: no expected animation calculation.
// The caller has already rendered at elapsed time 'now'.
void advanceIdle(ledfx::Renderer &r, uint32_t &now, uint32_t target,
                 ledfx::Rgb *out) {
  while (now < target) {
    uint32_t dt = target - now;
    if (dt > 1000) dt = 1000;
    now += dt;
    r.render(input(now), out);
  }
}

// Fresh renderer; first render has dt=0, then every dt is <=1000.
void fixedFrame(int anim, uint32_t elapsed, ledfx::Rgb *out) {
  ledfx::Renderer r(0x12345678u);
  r.setConfig(idleConfig(anim));
  uint32_t now = 0;
  r.render(input(now), out);
  advanceIdle(r, now, elapsed, out);
}

void checkWipeFrame(const ledfx::Rgb *out, int n,
                    const ledfx::Rgb &current,
                    const ledfx::Rgb &previous) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    CHECK(rgbEq(out[i], i < n ? current : previous));
  }
}

// Q4 W1/W2, Q1/E12: genuine 20-byte v2 and 16-byte v1 input. Amended by SPEC-V3 V1, V7, VV1 (2026-12-22):
// values are written as 36-byte v3,
// and by SPEC-PADS PS1, PV1 (2026-12-22): as 48-byte v4.
void test_q4_w1_w2_defaults_and_v1() {
  beginTest("Q4_W1_W2_exact_defaults_and_16_byte_v1");
  CHECK(badge::PROTO_VERSION == 4);
  CHECK(badge::SETTINGS_LEN == 48);
  CHECK(badge::SETTINGS_LEN_V2 == 20);
  CHECK(badge::STATUS_LEN == 10);

  const uint8_t w1[20] = {
    0x02,0x00,0xFF,0x19,0x3C,0x14,0x0F,0x0F,0x0A,0x14,
    0x14,0x14,0x14,0x14,0x14,0x03,0x08,0x0A,0x02,0xFF
  };
  const uint8_t v1[16] = {
    0x01,0x00,0xFF,0x19,0x3C,0x14,0x0F,0x0F,
    0x0A,0x14,0x14,0x14,0x14,0x14,0x14,0x03
  };
  const uint8_t pv1[48] = {
    0x04,0x00,0xFF,0x19,0x3C,0x14,0x0F,0x0F,0x0A,0x14,
    0x14,0x14,0x14,0x14,0x14,0x03,0x08,0x0A,0x02,0xFF,
    0x00,0x3A,0x1F,0xFF,0xC8,0x1F,0xE0,0xFF,0x2E,0x88,0xFF,0x9A,0x2E,0x00,0x00,0x20,
    0x01,0xFF,0x03,0x0C,0x02,0x0B,0x05,0x00,0x04,0x00,0x06,0x00
  };
  uint8_t out[48];
  memset(out, 0xAA, sizeof(out));
  badge::encodeSettings(badge::defaults(), out);
  CHECK(memcmp(out, pv1, sizeof(pv1)) == 0);

  badge::Settings s = badge::defaults();
  s.idleAnim = 3;
  s.idleSpeedX10 = 40;
  s.idleCycleMin = 60;
  s.idleBrightness = 8;
  CHECK(badge::decodeSettings(v1, sizeof(v1), &s) ==
        badge::DECODE_OK);
  CHECK(badge::equal(s, badge::defaults()));
  CHECK(s.idleAnim == 8);
  CHECK(s.idleSpeedX10 == 10);
  CHECK(s.idleCycleMin == 2);
  CHECK(s.idleBrightness == 255);
  badge::encodeSettings(s, out);
  CHECK(memcmp(out, pv1, sizeof(pv1)) == 0);

  CHECK(badge::decodeSettings(w1, sizeof(w1), &s) ==
        badge::DECODE_OK);
  CHECK(badge::equal(s, badge::defaults()));
  endTest();
}

// Q4 W3: literal input and literal clamped output.
void test_q4_w3_clamp_bytes() {
  beginTest("Q4_W3_exact_clamped_bytes");
  const uint8_t raw[20] = {
    0x02,0x07,0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x00,
    0xFF,0x05,0x78,0x79,0x04,0xFF,0x09,0x00,0x00,0x00
  };
  const uint8_t expected[48] = {
    0x04,0x00,0x08,0x64,0xC8,0x3C,0x28,0x64,0x20,0x05,
    0x78,0x05,0x78,0x78,0x05,0x14,0x08,0x02,0x01,0x08,
    0x00,0x3A,0x1F,0xFF,0xC8,0x1F,0xE0,0xFF,0x2E,0x88,0xFF,0x9A,0x2E,0x00,0x00,0x20,
    0x01,0xFF,0x03,0x0C,0x02,0x0B,0x05,0x00,0x04,0x00,0x06,0x00
  };
  badge::Settings s;
  CHECK(badge::decodeSettings(raw, sizeof(raw), &s) ==
        badge::DECODE_OK);
  uint8_t out[48];
  badge::encodeSettings(s, out);
  CHECK(memcmp(out, expected, sizeof(expected)) == 0);
  endTest();
}

// Q4 W4, Q1 and B2: reject lengths/versions without modifying output.
void test_q4_w4_errors() {
  beginTest("Q4_W4_lengths_versions_and_unchanged_output");
  uint8_t raw[21] = {
    0x02,0x00,0xFF,0x19,0x3C,0x14,0x0F,0x0F,0x0A,0x14,
    0x14,0x14,0x14,0x14,0x14,0x03,0x08,0x0A,0x02,0xFF,0x00
  };
  badge::Settings sentinel = badge::defaults();
  sentinel.mode = 2;
  sentinel.idleAnim = 5;
  sentinel.idleBrightness = 128;
  badge::Settings out = sentinel;

  CHECK(badge::decodeSettings(raw, 19, &out) ==
        badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));
  CHECK(badge::decodeSettings(raw, 21, &out) ==
        badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));

  raw[0] = 1; // A 20-byte v1 value is invalid; it is not padded v1.
  CHECK(badge::decodeSettings(raw, 20, &out) ==
        badge::DECODE_BAD_VERSION);
  CHECK(badge::equal(out, sentinel));

  raw[0] = 2; // The first 16 bytes otherwise have v1-default contents.
  CHECK(badge::decodeSettings(raw, 16, &out) ==
        badge::DECODE_BAD_VERSION);
  CHECK(badge::equal(out, sentinel));

  CHECK(badge::decodeSettings(NULL, 20, &out) ==
        badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));
  CHECK(badge::decodeSettings(NULL, 0, &out) ==
        badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));
  CHECK(badge::decodeSettings(raw, 20, NULL) == badge::DECODE_OK);
  endTest();
}

// Q4 W5: all ten status bytes, including animation count and current idle.
void test_q4_w5_status_bytes() {
  beginTest("Q4_W5_exact_status_bytes");
  badge::Status st = {2, true, false, true, 127, 60, 5};
  const uint8_t expected[10] = {
    0x02,0x02,0x01,0x00,0x01,0x7F,0x3C,0x07,0x08,0x05  // X1: seven modes
  };
  uint8_t out[10];
  memset(out, 0xAA, sizeof(out));
  badge::encodeStatus(st, out);
  CHECK(memcmp(out, expected, sizeof(expected)) == 0);
  endTest();
}

// D2, Q3, S1/S4, B5: defaults, idle-field equality and config copying.
void test_d2_q3_config_and_settings() {
  beginTest("D2_Q3_defaults_equal_and_config_mapping");
  ledfx::Config d = ledfx::defaultConfig();
  CHECK(d.brightness == 255);
  CHECK(d.fallPxPerS == 25);
  CHECK(d.peakHoldMs == 600);
  CHECK(d.cometPxPerS == 20);
  CHECK(d.beatRatioX10 == 15);
  CHECK(d.classicColorMs == 1500);
  CHECK(d.idleAnim == 8);
  CHECK(d.idleSpeedX10 == 10);
  CHECK(d.idleCycleMin == 2);
  CHECK(d.idleBrightness == 255);
  CHECK(configEq(d, badge::toRendererConfig(badge::defaults())));

  badge::Settings s = badge::defaults(), changed = s;
  changed.idleAnim = 7; CHECK(!badge::equal(s, changed));
  changed = s; changed.idleSpeedX10 = 20;
  CHECK(!badge::equal(s, changed));
  changed = s; changed.idleCycleMin = 1;
  CHECK(!badge::equal(s, changed));
  changed = s; changed.idleBrightness = 128;
  CHECK(!badge::equal(s, changed));

  s.idleAnim = 7;
  s.idleSpeedX10 = 20;
  s.idleCycleMin = 1;
  s.idleBrightness = 128;
  ledfx::Config c = badge::toRendererConfig(s);
  CHECK(c.idleAnim == 7);
  CHECK(c.idleSpeedX10 == 20);
  CHECK(c.idleCycleMin == 1);
  CHECK(c.idleBrightness == 128);

  ledfx::Renderer r(1);
  CHECK(configEq(r.config(), d));
  c.idleAnim = 255;
  c.idleSpeedX10 = 0;
  c.idleCycleMin = 0;
  r.setConfig(c);
  CHECK(configEq(r.config(), c)); // B5 stores even exceptional values.
  endTest();
}

// D5: exercise the precedence chain with distinguishable exact pictures.
void test_d5_precedence() {
  beginTest("D5_bonded_pairing_link_overlay_muted_idle_music");
  ledfx::Renderer r(1);
  r.setConfig(idleConfig(ledfx::IDLE_WIPE));
  ledfx::Rgb out[8];

  // Disconnected + playing + muted still chooses IDLE on first render.
  r.render(input(0, false, true, true, 32767), out);
  checkWipeFrame(out, 1, WIPE_C[0], BLACK);

  // Ordinary overlays show while disconnected and override idle.
  r.notify(ledfx::EVENT_VOLUME, 0);
  r.render(input(0, false, true, false, 32767), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{70, 70, 70}));
  r.render(input(0, false, true, true, 32767), out);
  CHECK(rgbEq(out[0], ledfx::Rgb{120, 0, 0}));
  for (int i = 1; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));

  r.setPairing(true);
  r.render(input(0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 10}));
  r.notify(ledfx::EVENT_BONDED, 0);
  r.render(input(0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 120, 0}));

  // B8: replace the bonded overlay; pairing remains above ordinary overlays.
  r.notify(ledfx::EVENT_VOLUME, 0);
  r.render(input(100, true, true, true, 32767), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 32}));

  r.setPairing(false);
  r.render(input(100, true, true, true, 32767), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));
  r.render(input(1099, true, true, true, 32767), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));

  // Link expires at 1100; the separate volume overlay is still active.
  r.render(input(1100, true, true, true, 32767), out);
  CHECK(rgbEq(out[0], ledfx::Rgb{120, 0, 0}));
  for (int i = 1; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));

  r.render(input(1200, true, false, true, 32767), out);
  CHECK(rgbEq(out[0], ledfx::Rgb{40, 0, 0}));
  for (int i = 1; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));

  // Connected but paused and unmuted chooses idle.
  r.render(input(1200, true, false, false, 32767), out);
  checkWipeFrame(out, 1, WIPE_C[1], WIPE_C[0]);

  r.render(input(1200, true, true, false, 32767), out);
  CHECK(frameEq(out, GRADIENT_FULL));

  r.render(input(1200, false, true, true, 32767), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));
  r.render(input(2200, false, true, true, 32767), out);
  // t=2200: q=14, k=1, n=7. Disconnected mute cannot suppress idle.
  checkWipeFrame(out, 7, WIPE_C[1], WIPE_C[0]);
  endTest();
}

// E11: no initial flash, exact start/+999/+1000 boundaries in both directions.
void test_e11_link_flash_boundaries() {
  beginTest("E11_first_render_and_exact_1000_ms_link_flashes");
  ledfx::Rgb out[8];

  ledfx::Renderer initiallyConnected(2);
  initiallyConnected.setConfig(idleConfig(ledfx::IDLE_WIPE));
  initiallyConnected.render(input(900, true, false), out);
  checkWipeFrame(out, 1, WIPE_C[0], BLACK); // First dt is zero.

  ledfx::Renderer r(2);
  r.setConfig(idleConfig(ledfx::IDLE_WIPE));
  r.render(input(0), out);
  checkWipeFrame(out, 1, WIPE_C[0], BLACK);

  r.render(input(100, true, false), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));
  r.render(input(1099, true, false), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));
  r.render(input(1100, true, false), out);
  checkWipeFrame(out, 8, WIPE_C[0], BLACK);

  r.render(input(1200), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));
  r.render(input(2199), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));
  r.render(input(2200), out);
  checkWipeFrame(out, 7, WIPE_C[1], WIPE_C[0]);
  endTest();
}

// E11: external link notifications do nothing, including to the overlay slot.
void test_e11_external_notify_ignored() {
  beginTest("E11_external_link_notifications_are_ignored");
  ledfx::Renderer r(3);
  r.setConfig(idleConfig(ledfx::IDLE_WIPE));
  ledfx::Rgb out[8];
  r.render(input(0), out);

  r.notify(ledfx::EVENT_LINK_UP, 0);
  r.render(input(0), out);
  checkWipeFrame(out, 1, WIPE_C[0], BLACK);
  r.notify(ledfx::EVENT_LINK_DOWN, 0);
  r.render(input(0), out);
  checkWipeFrame(out, 1, WIPE_C[0], BLACK);

  r.notify(ledfx::EVENT_VOLUME, 0);
  r.notify(ledfx::EVENT_LINK_UP, 0);
  r.render(input(0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{70, 70, 70}));
  r.notify(ledfx::EVENT_LINK_DOWN, 0);
  r.render(input(0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{70, 70, 70}));
  endTest();
}

// E11/B9: hiding does not pause, queue, or preserve expired flashes/overlays.
void test_e11_hidden_expiry_and_replacement() {
  beginTest("E11_hidden_expiry_and_newer_link_replaces_older");
  ledfx::Renderer r(4);
  r.setConfig(idleConfig(ledfx::IDLE_WIPE));
  ledfx::Rgb out[8];
  r.render(input(0), out);
  r.setPairing(true);
  r.notify(ledfx::EVENT_VOLUME, 0);
  r.render(input(100, true, false), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 32}));
  r.render(input(1100, true, false), out); // Link expiry observed hidden.
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 32}));
  r.render(input(1200, true, false), out); // Overlay expiry observed hidden.
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 54}));
  r.setPairing(false);
  r.render(input(1200, true, false), out);
  checkWipeFrame(out, 1, WIPE_C[1], WIPE_C[0]);

  r.render(input(1300), out); // Down starts.
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));
  r.render(input(1500, true, false), out); // Up replaces down.
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));
  r.render(input(2300, true, false), out); // Old down expiry is irrelevant.
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));
  r.render(input(2499, true, false), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 90, 90}));
  r.render(input(2500, true, false), out);
  checkWipeFrame(out, 1, WIPE_C[2], WIPE_C[1]);
  endTest();
}

// D8/E3: literal rainbow frames at hue boundaries and one full turn.
void test_e3_rainbow_exact() {
  beginTest("D8_E3_RAINBOW_exact_frames");
  ledfx::Rgb out[8];
  fixedFrame(ledfx::IDLE_RAINBOW, 0, out);
  CHECK(frameEq(out, RAINBOW_0));
  fixedFrame(ledfx::IDLE_RAINBOW, 15, out);
  CHECK(frameEq(out, RAINBOW_0));
  fixedFrame(ledfx::IDLE_RAINBOW, 16, out);
  CHECK(frameEq(out, RAINBOW_16));
  fixedFrame(ledfx::IDLE_RAINBOW, 4096, out);
  CHECK(frameEq(out, RAINBOW_0));
  endTest();
}

// D8/E3: theater step and colour divisions both floor.
void test_e3_theater_exact() {
  beginTest("D8_E3_THEATER_exact_frames");
  const uint32_t times[5] = {0, 149, 150, 300, 450};
  const ledfx::Rgb expected[5][8] = {
    {{255,0,0},{0,0,0},{0,0,0},{255,0,0},
     {0,0,0},{0,0,0},{255,0,0},{0,0,0}},
    {{249,6,0},{0,0,0},{0,0,0},{249,6,0},
     {0,0,0},{0,0,0},{249,6,0},{0,0,0}},
    {{0,0,0},{0,0,0},{249,6,0},{0,0,0},
     {0,0,0},{249,6,0},{0,0,0},{0,0,0}},
    {{0,0,0},{243,12,0},{0,0,0},{0,0,0},
     {243,12,0},{0,0,0},{0,0,0},{243,12,0}},
    {{234,21,0},{0,0,0},{0,0,0},{234,21,0},
     {0,0,0},{0,0,0},{234,21,0},{0,0,0}}
  };
  for (int j = 0; j < 5; ++j) {
    ledfx::Rgb out[8];
    fixedFrame(ledfx::IDLE_THEATER, times[j], out);
    CHECK(frameEq(out, expected[j]));
  }
  endTest();
}

// E4: first pixel exists at zero; each next colour overwrites its predecessor.
void test_e4_wipe_exact() {
  beginTest("E4_WIPE_exact_fill_and_k3_colour_wrap");
  const uint32_t times[10] = {
    0,149,150,1049,1050,1199,1200,2400,3600,3750
  };
  const int n[10] = {1,1,2,7,8,8,1,1,1,2};
  const int k[10] = {0,0,0,0,0,0,1,2,3,3};
  for (int j = 0; j < 10; ++j) {
    ledfx::Rgb out[8];
    fixedFrame(ledfx::IDLE_WIPE, times[j], out);
    checkWipeFrame(out, n[j], WIPE_C[k[j]],
                   k[j] == 0 ? BLACK : WIPE_C[k[j] - 1]);
  }
  endTest();
}

// E5: endpoints, both directions, nearest-pixel head and floored tails.
void test_e5_larson_exact() {
  beginTest("E5_LARSON_exact_endpoints_and_directional_tails");
  const uint32_t times[5] = {0,400,800,1200,1600};
  const ledfx::Rgb expected[5][8] = {
    {{255,0,0},{0,0,0},{0,0,0},{0,0,0},
     {0,0,0},{0,0,0},{0,0,0},{0,0,0}},
    {{0,0,0},{0,0,0},{14,1,0},{56,7,0},
     {225,30,0},{0,0,0},{0,0,0},{0,0,0}},
    {{0,0,0},{0,0,0},{0,0,0},{0,0,0},
     {0,0,0},{12,3,0},{48,15,0},{195,60,0}},
    {{0,0,0},{0,0,0},{0,0,0},{0,0,0},
     {165,90,0},{41,22,0},{10,5,0},{0,0,0}},
    {{135,120,0},{0,0,0},{0,0,0},{0,0,0},
     {0,0,0},{0,0,0},{0,0,0},{0,0,0}}
  };
  for (int j = 0; j < 5; ++j) {
    ledfx::Rgb out[8];
    fixedFrame(ledfx::IDLE_LARSON, times[j], out);
    CHECK(frameEq(out, expected[j]));
  }
  // At t=57, head=(399+400)/800=0; at 58 it is 1.
  ledfx::Rgb out[8];
  fixedFrame(ledfx::IDLE_LARSON, 57, out);
  CHECK(rgbEq(out[0], ledfx::Rgb{252,3,0}));
  for (int i = 1; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));
  fixedFrame(ledfx::IDLE_LARSON, 58, out);
  CHECK(rgbEq(out[0], ledfx::Rgb{63,0,0}));
  CHECK(rgbEq(out[1], ledfx::Rgb{252,3,0}));
  for (int i = 2; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));
  endTest();
}

// E8: k values 16,17,136,255,136,16; channel scales floor exactly.
void test_e8_breathe_exact() {
  beginTest("E8_BREATHE_exact_triangle_and_channel_floors");
  const uint32_t times[6] = {0,4,750,1500,2250,3000};
  const ledfx::Rgb expected[6] = {
    {16,0,0}, {17,0,0}, {118,17,0},
    {186,69,0}, {80,56,0}, {7,8,0}
  };
  for (int j = 0; j < 6; ++j) {
    ledfx::Rgb out[8];
    fixedFrame(ledfx::IDLE_BREATHE, times[j], out);
    CHECK(allPixelsEq(out, expected[j]));
  }
  endTest();
}

// E6/E7/E9: no events at zero and exact pre-event initial pictures.
void test_e6_e7_e9_initial_frames() {
  beginTest("E6_E7_E9_initial_and_pre_event_frames");
  ledfx::Rgb out[8];
  const uint32_t fireTimes[3] = {0,1,59};
  const uint32_t twinkleTimes[3] = {0,119,120};
  const uint32_t cometTimes[3] = {0,1,699};
  for (int j = 0; j < 3; ++j) {
    fixedFrame(ledfx::IDLE_FIRE, fireTimes[j], out);
    CHECK(allPixelsEq(out, ledfx::Rgb{64,8,0}));
    fixedFrame(ledfx::IDLE_TWINKLE, twinkleTimes[j], out);
    // A newly spawned twinkle has age zero and thus zero brightness.
    CHECK(allPixelsEq(out, BLACK));
    fixedFrame(ledfx::IDLE_COMETS, cometTimes[j], out);
    CHECK(allPixelsEq(out, BLACK));
  }
  endTest();
}

// E2: identical idle time/event schedules at speed 20 versus twice the dt at 10.
void test_e2_speed_equivalence() {
  beginTest("E2_speed20_dt_equals_speed10_twice_dt");
  for (int anim = 0; anim < 8; ++anim) {
    ledfx::Renderer a(77), b(77);
    a.setConfig(idleConfig(anim, 20));
    b.setConfig(idleConfig(anim, 10));
    ledfx::Rgb x[8], y[8];
    uint32_t ta = 0, tb = 0;
    a.render(input(ta), x);
    b.render(input(tb), y);
    CHECK(frameEq(x, y));
    for (int step = 0; step < 400; ++step) {
      const uint32_t dt = 1u + (uint32_t(step) * 37u) % 500u;
      ta += dt;
      tb += 2u * dt;
      a.render(input(ta), x);
      b.render(input(tb), y);
      CHECK(frameEq(x, y));
    }
  }
  endTest();
}

// E2: fractional milliseconds accumulate, including across speed changes.
void test_e2_remainder_carry() {
  beginTest("E2_speed15_one_ms_steps_and_remainder_across_changes");
  ledfx::Renderer r(1);
  ledfx::Config c = idleConfig(ledfx::IDLE_RAINBOW, 15);
  r.setConfig(c);
  ledfx::Rgb out[8];
  r.render(input(0), out);
  for (uint32_t t = 1; t <= 32; ++t) {
    r.render(input(t), out);
    if (t == 10) CHECK(frameEq(out, RAINBOW_0));  // idleMs=15.
    if (t == 11) CHECK(frameEq(out, RAINBOW_16)); // idleMs=16.
    if (t == 21) CHECK(frameEq(out, RAINBOW_16)); // idleMs=31.
    if (t == 22) CHECK(rgbEq(out[0], ledfx::Rgb{249,6,0})); // 33.
    if (t == 32) CHECK(rgbEq(out[0], ledfx::Rgb{246,9,0})); // 48.
  }

  ledfx::Renderer changed(1);
  changed.setConfig(c);
  changed.render(input(0), out);
  changed.render(input(1), out); // idleMs=1, remainder=5.
  c.idleSpeedX10 = 5;
  changed.setConfig(c);
  changed.render(input(2), out); // u=5+5=10: idleMs=2, remainder=0.
  c.idleSpeedX10 = 10;
  changed.setConfig(c);
  changed.render(input(16), out); // idleMs=16, not 15.
  CHECK(frameEq(out, RAINBOW_16));
  endTest();
}

// R5/E2: first dt=0 regardless of timestamp; later dt is clamped at 1000.
void test_r5_e2_clock_clamp() {
  beginTest("R5_E2_first_dt_zero_and_1000_ms_clamp");
  ledfx::Renderer a(12), b(12);
  a.setConfig(idleConfig(ledfx::IDLE_RAINBOW));
  b.setConfig(idleConfig(ledfx::IDLE_RAINBOW));
  ledfx::Rgb x[8], y[8];
  a.render(input(123456), x);
  b.render(input(0), y);
  CHECK(frameEq(x, RAINBOW_0));
  CHECK(frameEq(x, y));
  a.render(input(128456), x); // Raw dt=5000, effective dt=1000.
  b.render(input(1000), y);
  CHECK(frameEq(x, y));
  a.render(input(128456), x); // Repeated timestamp advances nothing.
  CHECK(frameEq(x, y));
  endTest();
}

// E2/E3: every animation advances while hidden and changing selection resets none.
void test_e2_e3_hidden_animation_state() {
  beginTest("E2_E3_all_idle_states_advance_hidden_without_selection_reset");
  const int randomAnims[3] = {
    ledfx::IDLE_TWINKLE, ledfx::IDLE_FIRE, ledfx::IDLE_COMETS
  };
  for (int j = 0; j < 3; ++j) {
    ledfx::Renderer shown(99), hidden(99);
    ledfx::Config selected = idleConfig(randomAnims[j]);
    shown.setConfig(selected);
    hidden.setConfig(idleConfig(ledfx::IDLE_RAINBOW));
    hidden.setPairing(true);
    ledfx::Rgb a[8], b[8];
    for (uint32_t t = 0; t <= 10000; t += 100) {
      shown.render(input(t), a);
      hidden.render(input(t), b);
    }
    hidden.setConfig(selected);
    hidden.setPairing(false);
    shown.render(input(10000), a);
    hidden.render(input(10000), b);
    CHECK(frameEq(a, b));
  }

  ledfx::Renderer r(1);
  r.setConfig(idleConfig(ledfx::IDLE_RAINBOW));
  ledfx::Rgb out[8];
  r.render(input(0, true, true), out);
  r.render(input(16, true, true), out); // Idle clock advances behind music.
  r.render(input(16, true, false), out);
  CHECK(frameEq(out, RAINBOW_16));
  endTest();
}

// D2: effective zero speed/cycle are one; invalid animation is cycle.
void test_d2_effective_values() {
  beginTest("D2_zero_as_one_and_invalid_animation_as_cycle");
  ledfx::Renderer a(123), b(123);
  ledfx::Config ca = idleConfig(255, 0);
  ca.idleCycleMin = 0;
  ledfx::Config cb = idleConfig(8, 1);
  cb.idleCycleMin = 1;
  a.setConfig(ca);
  b.setConfig(cb);
  ledfx::Rgb x[8], y[8];
  for (uint32_t t = 0; t <= 60000; t += 1000) {
    a.render(input(t), x);
    b.render(input(t), y);
    CHECK(frameEq(x, y));
    CHECK(a.idleAnim() == b.idleAnim());
  }
  CHECK(a.idleAnim() == 1);
  endTest();
}

// R3/R1/R2/D10: long deterministic runs at every representable config speed.
// This includes all protocol speeds 2..40, zero-as-one, and direct API values.
void test_r3_r1_r2_stochastic_all_speeds() {
  beginTest("R3_R1_R2_TWINKLE_FIRE_COMETS_all_uint8_speeds");
  const int anims[3] = {
    ledfx::IDLE_TWINKLE, ledfx::IDLE_FIRE, ledfx::IDLE_COMETS
  };
  for (int j = 0; j < 3; ++j) {
    for (int speed = 0; speed <= 255; ++speed) {
      ledfx::Renderer a(0xAABBCCDDu), b(0xAABBCCDDu);
      ledfx::Config c = idleConfig(anims[j], speed);
      a.setConfig(c);
      b.setConfig(c);
      uint32_t t = 0;
      for (int step = 0; step <= 600; ++step) {
        ledfx::Rgb x[8], y[8];
        // Different prior output contents must not affect any output pixel.
        memset(x, 0xAA, sizeof(x));
        memset(y, 0x55, sizeof(y));
        a.render(input(t), x);
        b.render(input(t), y);
        CHECK(frameEq(x, y));
        CHECK(checkR1(x));
        CHECK(checkR1(y));
        t += 251; // More than 150 real seconds per animation and speed.
      }
    }
  }
  endTest();
}

// E1/R3: seed zero is equivalent to seed one for idle randomness.
void test_e1_zero_seed() {
  beginTest("E1_idle_rng_seed_zero_is_one");
  ledfx::Renderer a(0), b(1);
  ledfx::Rgb x[8], y[8];
  uint32_t t = 0;
  for (int anim = 0; anim < 8; ++anim) {
    ledfx::Config c = idleConfig(anim);
    a.setConfig(c);
    b.setConfig(c);
    for (int step = 0; step < 100; ++step) {
      a.render(input(t), x);
      b.render(input(t), y);
      CHECK(frameEq(x, y));
      t += 97;
    }
  }
  endTest();
}

// E10: real idle time, exact minute boundaries, and eight-minute wrap.
void test_e10_cycle_boundaries() {
  beginTest("E10_cycle_exact_minutes_and_eight_minute_wrap");
  ledfx::Renderer r(5);
  ledfx::Config c = idleConfig(8, 40); // Speed must not accelerate cycling.
  c.idleCycleMin = 1;
  r.setConfig(c);
  CHECK(r.idleAnim() == 0);
  ledfx::Rgb out[8];
  uint32_t now = 0;
  r.render(input(now), out);
  CHECK(r.idleAnim() == 0);
  for (uint32_t minute = 1; minute <= 8; ++minute) {
    advanceIdle(r, now, minute * 60000u - 1u, out);
    CHECK(r.idleAnim() == int(minute - 1u));
    advanceIdle(r, now, minute * 60000u, out);
    CHECK(r.idleAnim() == int(minute % 8u));
  }
  endTest();
}

// E10: branch-selected accounting; music and other higher branches stop cycling.
void test_e10_cycle_pauses_and_restarts() {
  beginTest("E10_cycle_pauses_for_music_pairing_overlay_and_fixed_to_cycle_reset");
  ledfx::Renderer r(6);
  ledfx::Config c = idleConfig(8);
  c.idleCycleMin = 1;
  r.setConfig(c);
  ledfx::Rgb out[8];
  r.render(input(0, true, false), out);
  for (uint32_t t = 1000; t <= 59000; t += 1000)
    r.render(input(t, true, false), out);
  CHECK(r.idleAnim() == 0);

  for (uint32_t t = 60000; t <= 179000; t += 1000)
    r.render(input(t, true, true, false, 32767), out);
  CHECK(r.idleAnim() == 0);

  // Only this render's 1000 ms is added: cycleMs reaches exactly 60000.
  r.render(input(180000, true, false), out);
  CHECK(r.idleAnim() == 1);

  c.idleAnim = ledfx::IDLE_FIRE;
  r.setConfig(c);
  r.render(input(180000, true, false), out);
  CHECK(r.idleAnim() == ledfx::IDLE_FIRE);
  c.idleAnim = 8;
  r.setConfig(c);
  // idleAnim() reports the most recent render until another render occurs.
  CHECK(r.idleAnim() == ledfx::IDLE_FIRE);
  r.render(input(180000, true, false), out);
  CHECK(r.idleAnim() == 0);

  r.setPairing(true);
  for (uint32_t t = 181000; t <= 240000; t += 1000)
    r.render(input(t, true, false), out);
  r.setPairing(false);
  r.render(input(240000, true, false), out);
  CHECK(r.idleAnim() == 0);

  // Fill 59000 ms, hide one 1000-ms interval behind an overlay.
  for (uint32_t t = 241000; t <= 299000; t += 1000)
    r.render(input(t, true, false), out);
  r.notify(ledfx::EVENT_VOLUME, 299000);
  r.render(input(300000, true, false), out);
  CHECK(r.idleAnim() == 0);
  r.render(input(300200, true, false), out); // Expired: add this dt=200.
  CHECK(r.idleAnim() == 0);
  r.render(input(301000, true, false), out); // Add 800, reaches 60000.
  CHECK(r.idleAnim() == 1);
  endTest();
}

// D9/C2/E3: two distinct integer scales, in the specified order.
void test_d9_c2_brightness_exact() {
  beginTest("D9_C2_idle_then_global_brightness_exact");
  ledfx::Renderer r(1);
  ledfx::Config c = idleConfig(ledfx::IDLE_WIPE);
  c.idleBrightness = 128;
  r.setConfig(c);
  ledfx::Rgb out[8];
  r.render(input(0), out);
  // C0=(192,63,0); idle scale gives (96,31,0).
  CHECK(rgbEq(out[0], ledfx::Rgb{96,31,0}));
  for (int i = 1; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));

  c.brightness = 100;
  r.setConfig(c);
  r.render(input(0), out);
  // (96,31,0)*100/255=(37,12,0). Combining scales would differ.
  CHECK(rgbEq(out[0], ledfx::Rgb{37,12,0}));
  for (int i = 1; i < 8; ++i) CHECK(rgbEq(out[i], BLACK));

  c.idleBrightness = 0;
  c.brightness = 255;
  r.setConfig(c);
  r.render(input(0), out);
  CHECK(allPixelsEq(out, BLACK));

  r.setPairing(true);
  r.render(input(500), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0,0,120}));
  c.brightness = 128;
  r.setConfig(c);
  r.render(input(500), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0,0,60}));

  r.notify(ledfx::EVENT_BONDED, 500);
  r.render(input(500), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0,60,0}));
  endTest();
}

// D9: idleBrightness does not dim a link flash; C2 still applies.
void test_d9_link_brightness() {
  beginTest("D9_C2_link_flash_uses_only_global_brightness");
  ledfx::Renderer r(1);
  ledfx::Config c = idleConfig(ledfx::IDLE_WIPE);
  c.idleBrightness = 0;
  c.brightness = 128;
  r.setConfig(c);
  ledfx::Rgb out[8];
  r.render(input(0), out);
  r.render(input(100, true, false), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0,45,45}));
  r.render(input(200), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0,0,60}));
  endTest();
}

// R3/R4/D10: every fixed animation and cycling cross uint32 wrap.
// Offset is exactly 2^32-5000; the offset stream wraps at elapsed 5000.
void test_r3_r4_wrap_invariance() {
  beginTest("R3_R4_idle_wrap_invariance_offset_2pow32_minus_5000");
  const uint32_t offset = UINT32_C(0xFFFFEC78);
  for (int anim = 0; anim <= 8; ++anim) {
    ledfx::Renderer a(0xDEADBEEFu), b(0xDEADBEEFu);
    ledfx::Config c = idleConfig(anim, 15);
    c.idleCycleMin = 1;
    a.setConfig(c);
    b.setConfig(c);
    for (uint32_t t = 0; t <= 65000; t += 125) {
      if (t == 2500) {
        c.idleSpeedX10 = 23;
        c.idleBrightness = 128;
        a.setConfig(c); b.setConfig(c);
      }
      if (t == 4000) {
        a.setPairing(true); b.setPairing(true);
      }
      if (t == 4500) {
        a.notify(ledfx::EVENT_BONDED, t);
        b.notify(ledfx::EVENT_BONDED, t + offset);
      }
      if (t == 6000) {
        a.setPairing(false); b.setPairing(false);
      }
      if (t == 7000) {
        a.nextMode(t); b.nextMode(t + offset);
      }
      if (t == 8500) {
        a.prevMode(t); b.prevMode(t + offset);
      }
      if (t == 10000) {
        a.notify(ledfx::EVENT_VOLUME, t);
        b.notify(ledfx::EVENT_VOLUME, t + offset);
      }
      // Both connection transitions create flashes around wrap.
      bool connected = t >= 4750 && t < 6250;
      ledfx::Rgb x[8], y[8];
      a.render(input(t, connected, false), x);
      b.render(input(t + offset, connected, false), y);
      CHECK(frameEq(x, y));
      CHECK(a.idleAnim() == b.idleAnim());
      CHECK(checkR1(x));
    }
  }
  endTest();
}

// E1: compare CLASSIC with the same music calls/timing/seed, while one
// renderer displays idle between observations and consumes many more idle
// RNG events. Both remain connected, avoiding link-flash interference.
// Exact random colours are deliberately unspecified; equality is required.
void test_e1_music_rng_unchanged() {
  beginTest("E1_CLASSIC_colour_sequence_independent_of_idle_activity");
  ledfx::Renderer idle(0x2468ACE1u), music(0x2468ACE1u);
  idle.setMode(ledfx::MODE_CLASSIC);
  music.setMode(ledfx::MODE_CLASSIC);
  ledfx::Config ci = idleConfig(ledfx::IDLE_TWINKLE, 40);
  ledfx::Config cm = idleConfig(ledfx::IDLE_RAINBOW, 1);
  idle.setConfig(ci);
  music.setConfig(cm);
  ledfx::Rgb a[8], b[8];

  for (uint32_t t = 0; t <= 30000; t += 250) {
    // No bass peaks: music COMET never consumes music randomness.
    idle.render(input(t, true, false, false, 32767), a);
    music.render(input(t, true, true, false, 32767), b);

    // Same-time observation adds dt=0 to both music colour timers.
    idle.render(input(t, true, true, false, 32767), a);
    music.render(input(t, true, true, false, 32767), b);
    CHECK(allPixelsEq(a, a[0]));
    CHECK(allPixelsEq(b, b[0]));
    CHECK(frameEq(a, b));

    if (t == 10000) {
      ci.idleAnim = ledfx::IDLE_FIRE;
      idle.setConfig(ci);
    }
    if (t == 20000) {
      ci.idleAnim = ledfx::IDLE_COMETS;
      idle.setConfig(ci);
    }
  }
  endTest();
}

} // namespace

int main() {
  test_q4_w1_w2_defaults_and_v1();
  test_q4_w3_clamp_bytes();
  test_q4_w4_errors();
  test_q4_w5_status_bytes();
  test_d2_q3_config_and_settings();
  test_d5_precedence();
  test_e11_link_flash_boundaries();
  test_e11_external_notify_ignored();
  test_e11_hidden_expiry_and_replacement();
  test_e3_rainbow_exact();
  test_e3_theater_exact();
  test_e4_wipe_exact();
  test_e5_larson_exact();
  test_e8_breathe_exact();
  test_e6_e7_e9_initial_frames();
  test_e2_speed_equivalence();
  test_e2_remainder_carry();
  test_r5_e2_clock_clamp();
  test_e2_e3_hidden_animation_state();
  test_d2_effective_values();
  test_r3_r1_r2_stochastic_all_speeds();
  test_e1_zero_seed();
  test_e10_cycle_boundaries();
  test_e10_cycle_pauses_and_restarts();
  test_d9_c2_brightness_exact();
  test_d9_link_brightness();
  test_r3_r4_wrap_invariance();
  test_e1_music_rng_unchanged();

  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed > 0 ? 1 : 0;
}
