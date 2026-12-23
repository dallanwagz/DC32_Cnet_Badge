#include "badge_settings.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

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

void endTest() {
  if (g_testFailed) {
    ++g_failed;
    printf("FAIL %s: %s\n", g_testName, g_failDetail);
  } else {
    ++g_passed;
    printf("PASS %s\n", g_testName);
  }
}

void recordFail(const char *file, int line, const char *expr) {
  if (!g_testFailed) {
    g_testFailed = true;
    snprintf(g_failDetail, sizeof(g_failDetail), "%s:%d: %s", file, line, expr);
  }
}

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      recordFail(__FILE__, __LINE__, #cond); \
    } \
  } while (0)

bool rgbEq(const ledfx::Rgb &a, const ledfx::Rgb &b) {
  return a.r == b.r && a.g == b.g && a.b == b.b;
}

bool frameEq(const ledfx::Rgb a[ledfx::NUM_LEDS], const ledfx::Rgb b[ledfx::NUM_LEDS]) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (!rgbEq(a[i], b[i])) return false;
  }
  return true;
}

bool allPixelsEq(const ledfx::Rgb out[ledfx::NUM_LEDS], const ledfx::Rgb &c) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    if (!rgbEq(out[i], c)) return false;
  }
  return true;
}

bool checkR1(const ledfx::Rgb out[ledfx::NUM_LEDS]) {
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    int sum = (int)out[i].r + (int)out[i].g + (int)out[i].b;
    if (sum > ledfx::MAX_PIXEL_SUM) return false;
  }
  return true;
}

bool configEq(const ledfx::Config &a, const ledfx::Config &b) {
  return a.brightness == b.brightness &&
         a.fallPxPerS == b.fallPxPerS &&
         a.peakHoldMs == b.peakHoldMs &&
         a.cometPxPerS == b.cometPxPerS &&
         a.beatRatioX10 == b.beatRatioX10 &&
         a.classicColorMs == b.classicColorMs;
}

uint32_t nextRand(uint32_t &s) {
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

uint8_t randRange(uint32_t &s, uint8_t lo, uint8_t hi) {
  return (uint8_t)(lo + (nextRand(s) % (uint32_t)(hi - lo + 1)));
}

ledfx::Inputs makeIn(uint32_t nowMs, uint16_t peak, uint16_t bassPeak,
                     bool connected, bool playing, bool muted, uint8_t volume) {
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

// --- Tests ---

// S1: "defaults() returns the P4 defaults. equal() compares every field."
void test_defaults_and_equal() {
  beginTest("defaults_and_equal");
  badge::Settings d = badge::defaults();
  CHECK(d.mode == 0);
  CHECK(d.brightness == 255);
  CHECK(d.fallPxPerS == 25);
  CHECK(d.peakHold10ms == 60);
  CHECK(d.cometPxPerS == 20);
  CHECK(d.beatRatioX10 == 15);
  CHECK(d.classicColor100ms == 15);
  CHECK(d.volStep == 10);
  for (int i = 0; i < badge::NUM_PADS; ++i) {
    CHECK(d.touchThreshold[i] == 20);
  }
  CHECK(d.touchHysteresis == 3);
  CHECK(badge::equal(d, badge::defaults()));

  badge::Settings m = d;
  m.mode = 1; CHECK(!badge::equal(d, m)); m = d;
  m.brightness = 254; CHECK(!badge::equal(d, m)); m = d;
  m.fallPxPerS = 26; CHECK(!badge::equal(d, m)); m = d;
  m.peakHold10ms = 61; CHECK(!badge::equal(d, m)); m = d;
  m.cometPxPerS = 21; CHECK(!badge::equal(d, m)); m = d;
  m.beatRatioX10 = 16; CHECK(!badge::equal(d, m)); m = d;
  m.classicColor100ms = 16; CHECK(!badge::equal(d, m)); m = d;
  m.volStep = 11; CHECK(!badge::equal(d, m)); m = d;
  for (int i = 0; i < badge::NUM_PADS; ++i) {
    m.touchThreshold[i] = 21;
    CHECK(!badge::equal(d, m));
    m = d;
  }
  m.touchHysteresis = 4; CHECK(!badge::equal(d, m));
  endTest();
}

// P7 V1, amended by SPEC-IDLE Q4 W1 and SPEC-V3 VV1 (2026-12-22): encode(defaults) is now the 36-byte v3 value
void test_p7_v1_encode_defaults() {
  beginTest("p7_v1_encode_defaults");
  const uint8_t expected[badge::SETTINGS_LEN] = {
    0x04, 0x00, 0xFF, 0x19, 0x3C, 0x14, 0x0F, 0x0F,
    0x0A, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x03,
    0x08, 0x0A, 0x02, 0xFF,
    0x00, 0x3A, 0x1F, 0xFF, 0xC8, 0x1F, 0xE0, 0xFF, 0x2E, 0x88, 0xFF, 0x9A, 0x2E, 0x00, 0x00, 0x20,
    0x01, 0xFF, 0x03, 0x0C, 0x02, 0x0B, 0x05, 0x00, 0x04, 0x00, 0x06, 0x00
  };  // the pad map: SPEC-PADS PV1
  uint8_t out[badge::SETTINGS_LEN];
  memset(out, 0xAA, sizeof(out));
  badge::encodeSettings(badge::defaults(), out);
  CHECK(memcmp(out, expected, badge::SETTINGS_LEN) == 0);
  endTest();
}

// P7 V2: "V2 decode(01 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF) = OK, and encoding the result gives 01 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14"
void test_p7_v2_decode_clamp_and_reencode() {
  beginTest("p7_v2_decode_clamp_and_reencode");
  // SPEC-IDLE Q1/E12: the 16-byte v1 input still decodes; it re-encodes as v4 with the idle and v3 defaults (SPEC-V3 V2).
  const uint8_t raw[badge::SETTINGS_LEN_V1] = {
    0x01, 0x07, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0x00, 0xFF, 0x05, 0x78, 0x79, 0x04, 0xFF
  };
  const uint8_t expected[badge::SETTINGS_LEN] = {
    0x04, 0x00, 0x08, 0x64, 0xC8, 0x3C, 0x28, 0x64,
    0x20, 0x05, 0x78, 0x05, 0x78, 0x78, 0x05, 0x14,
    0x08, 0x0A, 0x02, 0xFF,
    0x00, 0x3A, 0x1F, 0xFF, 0xC8, 0x1F, 0xE0, 0xFF, 0x2E, 0x88, 0xFF, 0x9A, 0x2E, 0x00, 0x00, 0x20,
    0x01, 0xFF, 0x03, 0x0C, 0x02, 0x0B, 0x05, 0x00, 0x04, 0x00, 0x06, 0x00
  };  // the pad map: SPEC-PADS PV1
  badge::Settings s = badge::defaults();
  CHECK(badge::decodeSettings(raw, sizeof(raw), &s) == badge::DECODE_OK);
  CHECK(s.mode == 0);
  CHECK(s.brightness == 8);
  CHECK(s.fallPxPerS == 100);
  CHECK(s.peakHold10ms == 200);
  CHECK(s.cometPxPerS == 60);
  CHECK(s.beatRatioX10 == 40);
  CHECK(s.classicColor100ms == 100);
  CHECK(s.volStep == 32);
  CHECK(s.touchThreshold[0] == 5);
  CHECK(s.touchThreshold[1] == 120);
  CHECK(s.touchThreshold[2] == 5);
  CHECK(s.touchThreshold[3] == 120);
  CHECK(s.touchThreshold[4] == 120);
  CHECK(s.touchThreshold[5] == 5);
  CHECK(s.touchHysteresis == 20);

  uint8_t reencoded[badge::SETTINGS_LEN];
  badge::encodeSettings(s, reencoded);
  CHECK(memcmp(reencoded, expected, badge::SETTINGS_LEN) == 0);
  endTest();
}

// P7 V3 / S2: "V3 decode of 15 bytes = BAD_LENGTH; of 17 bytes = BAD_LENGTH; of V1 with byte 0 = 02 = BAD_VERSION; of 0 bytes = BAD_LENGTH." "on error *out is unchanged" "decode with data == NULL and len == 0 returns BAD_LENGTH."
void test_p7_v3_decode_errors_and_unchanged() {
  beginTest("p7_v3_decode_errors_and_unchanged");
  const badge::Settings sentinel = {
    2, 111, 33, 77, 44, 22, 55, 12, {11, 22, 33, 44, 55, 66}, 9
  };

  const uint8_t b15[15] = {
    0x01, 0x00, 0xFF, 0x19, 0x3C, 0x14, 0x0F, 0x0F,
    0x0A, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14
  };
  badge::Settings out = sentinel;
  CHECK(badge::decodeSettings(b15, 15, &out) == badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));

  const uint8_t b17[17] = {
    0x01, 0x00, 0xFF, 0x19, 0x3C, 0x14, 0x0F, 0x0F,
    0x0A, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x03, 0x00
  };
  out = sentinel;
  CHECK(badge::decodeSettings(b17, 17, &out) == badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));

  uint8_t badVer[16] = {
    0x02, 0x00, 0xFF, 0x19, 0x3C, 0x14, 0x0F, 0x0F,
    0x0A, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x03
  };
  out = sentinel;
  CHECK(badge::decodeSettings(badVer, 16, &out) == badge::DECODE_BAD_VERSION);
  CHECK(badge::equal(out, sentinel));

  badVer[0] = 0x00;
  out = sentinel;
  CHECK(badge::decodeSettings(badVer, 16, &out) == badge::DECODE_BAD_VERSION);
  CHECK(badge::equal(out, sentinel));

  out = sentinel;
  CHECK(badge::decodeSettings(b15, 0, &out) == badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));

  out = sentinel;
  CHECK(badge::decodeSettings(NULL, 0, &out) == badge::DECODE_BAD_LENGTH);
  CHECK(badge::equal(out, sentinel));
  endTest();
}

// P4 as amended in SPEC.md: "mode 0..6 (out of range -> 0)"
void test_p4_clamp_mode() {
  beginTest("p4_clamp_mode");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;

  for (uint8_t m = 0; m <= 6; ++m) {
    buf[1] = m;
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.mode == m);
  }
  buf[1] = 7;
  CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
  CHECK(s.mode == 0);
  buf[1] = 255;
  CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
  CHECK(s.mode == 0);
  endTest();
}

// P4: "brightness min 8, max 255 ... every field outside its limits is clamped to the nearest limit"
void test_p4_clamp_brightness() {
  beginTest("p4_clamp_brightness");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {0, 7, 8, 255};
  const uint8_t exp[4] = {8, 8, 8, 255};
  for (int i = 0; i < 4; ++i) {
    buf[2] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.brightness == exp[i]);
  }
  endTest();
}

// P4: "fallPxPerS min 5, max 100 ... clamped to the nearest limit"
void test_p4_clamp_fall_px_per_s() {
  beginTest("p4_clamp_fall_px_per_s");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {4, 5, 100, 101};
  const uint8_t exp[4] = {5, 5, 100, 100};
  for (int i = 0; i < 4; ++i) {
    buf[3] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.fallPxPerS == exp[i]);
  }
  endTest();
}

// P4: "peakHold10ms min 0, max 200 ... clamped to the nearest limit"
void test_p4_clamp_peak_hold_10ms() {
  beginTest("p4_clamp_peak_hold_10ms");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[3] = {0, 200, 201};
  const uint8_t exp[3] = {0, 200, 200};
  for (int i = 0; i < 3; ++i) {
    buf[4] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.peakHold10ms == exp[i]);
  }
  endTest();
}

// P4: "cometPxPerS min 5, max 60 ... clamped to the nearest limit"
void test_p4_clamp_comet_px_per_s() {
  beginTest("p4_clamp_comet_px_per_s");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {4, 5, 60, 61};
  const uint8_t exp[4] = {5, 5, 60, 60};
  for (int i = 0; i < 4; ++i) {
    buf[5] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.cometPxPerS == exp[i]);
  }
  endTest();
}

// P4: "beatRatioX10 min 11, max 40 ... clamped to the nearest limit"
void test_p4_clamp_beat_ratio_x10() {
  beginTest("p4_clamp_beat_ratio_x10");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {10, 11, 40, 41};
  const uint8_t exp[4] = {11, 11, 40, 40};
  for (int i = 0; i < 4; ++i) {
    buf[6] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.beatRatioX10 == exp[i]);
  }
  endTest();
}

// P4: "classicColor100ms min 3, max 100 ... clamped to the nearest limit"
void test_p4_clamp_classic_color_100ms() {
  beginTest("p4_clamp_classic_color_100ms");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {2, 3, 100, 101};
  const uint8_t exp[4] = {3, 3, 100, 100};
  for (int i = 0; i < 4; ++i) {
    buf[7] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.classicColor100ms == exp[i]);
  }
  endTest();
}

// P4: "volStep min 1, max 32 ... clamped to the nearest limit"
void test_p4_clamp_vol_step() {
  beginTest("p4_clamp_vol_step");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {0, 1, 32, 33};
  const uint8_t exp[4] = {1, 1, 32, 32};
  for (int i = 0; i < 4; ++i) {
    buf[8] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.volStep == exp[i]);
  }
  endTest();
}

// P4: "touchThreshold[6] min 5, max 120 ... clamped to the nearest limit"
void test_p4_clamp_touch_thresholds() {
  beginTest("p4_clamp_touch_thresholds");
  const uint8_t ins[4] = {4, 5, 120, 121};
  const uint8_t exp[4] = {5, 5, 120, 120};
  for (int pad = 0; pad < badge::NUM_PADS; ++pad) {
    for (int i = 0; i < 4; ++i) {
      uint8_t buf[badge::SETTINGS_LEN];
      badge::encodeSettings(badge::defaults(), buf);
      buf[9 + pad] = ins[i];
      badge::Settings s;
      CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
      CHECK(s.touchThreshold[pad] == exp[i]);
    }
  }
  endTest();
}

// P4: "touchHysteresis min 1, max 20 ... clamped to the nearest limit"
void test_p4_clamp_touch_hysteresis() {
  beginTest("p4_clamp_touch_hysteresis");
  uint8_t buf[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), buf);
  badge::Settings s;
  const uint8_t ins[4] = {0, 1, 20, 21};
  const uint8_t exp[4] = {1, 1, 20, 20};
  for (int i = 0; i < 4; ++i) {
    buf[15] = ins[i];
    CHECK(badge::decodeSettings(buf, sizeof(buf), &s) == badge::DECODE_OK);
    CHECK(s.touchHysteresis == exp[i]);
  }
  endTest();
}

// P7 V6: "V6 decode(V1) = defaults; decode(encode(s)) = s for every s whose fields are within limits."
void test_p7_v6_decode_v1_and_random_roundtrip() {
  beginTest("p7_v6_decode_v1_and_random_roundtrip");
  const uint8_t v1[badge::SETTINGS_LEN_V1] = {  // SPEC-IDLE Q1: v1 input, 16 bytes
    0x01, 0x00, 0xFF, 0x19, 0x3C, 0x14, 0x0F, 0x0F,
    0x0A, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x03
  };
  badge::Settings d;
  CHECK(badge::decodeSettings(v1, sizeof(v1), &d) == badge::DECODE_OK);
  CHECK(badge::equal(d, badge::defaults()));

  uint32_t rng = 0xCAFEBABEu;
  for (int iter = 0; iter < 500; ++iter) {
    badge::Settings s;
    s.mode = randRange(rng, 0, 6);
    s.brightness = randRange(rng, 8, 255);
    s.fallPxPerS = randRange(rng, 5, 100);
    s.peakHold10ms = randRange(rng, 0, 200);
    s.cometPxPerS = randRange(rng, 5, 60);
    s.beatRatioX10 = randRange(rng, 11, 40);
    s.classicColor100ms = randRange(rng, 3, 100);
    s.volStep = randRange(rng, 1, 32);
    for (int p = 0; p < badge::NUM_PADS; ++p) {
      s.touchThreshold[p] = randRange(rng, 5, 120);
    }
    s.touchHysteresis = randRange(rng, 1, 20);
    s.idleAnim = randRange(rng, 0, 8);          // SPEC-IDLE Q1
    s.idleSpeedX10 = randRange(rng, 2, 40);
    s.idleCycleMin = randRange(rng, 1, 60);
    s.idleBrightness = randRange(rng, 8, 255);
    s.paletteStops = randRange(rng, 0, 4);       // SPEC-V3 V1
    for (int p = 0; p < 4; ++p) {
      s.palette[p].r = randRange(rng, 0, 255);
      s.palette[p].g = randRange(rng, 0, 255);
      s.palette[p].b = randRange(rng, 0, 255);
    }
    s.beatFlash = randRange(rng, 0, 1);
    s.dimAfterMin = randRange(rng, 0, 240);
    s.dimLevel = randRange(rng, 0, 255);
    s.padMap = pads::defaultMap();              // SPEC-PADS PM1..PM5
    for (int p = 1; p < pads::COUNT; ++p) {
      s.padMap.pad[p].tap = randRange(rng, 0, 0x10);
      s.padMap.pad[p].hold = pads::repeats(s.padMap.pad[p].tap) ? 0 : randRange(rng, 0, 0x10);
    }

    uint8_t buf[badge::SETTINGS_LEN];
    badge::encodeSettings(s, buf);
    CHECK(buf[0] == badge::PROTO_VERSION);
    badge::Settings decoded;
    CHECK(badge::decodeSettings(buf, sizeof(buf), &decoded) == badge::DECODE_OK);
    CHECK(badge::equal(decoded, s));
  }
  endTest();
}

// P7 V4 / P2 / P5 / S3: "V4 encodePads(raw = 61, 75, 57, 1000, 65535, 0; mask = 0x21) = 3D 00 4B 00 39 00 E8 03 FF FF 00 00 21"
void test_p7_v4_encode_pads_and_endianness() {
  beginTest("p7_v4_encode_pads_and_endianness");
  const uint16_t raw1[badge::NUM_PADS] = {61, 75, 57, 1000, 65535, 0};
  const uint8_t exp1[badge::PADS_LEN] = {
    0x3D, 0x00, 0x4B, 0x00, 0x39, 0x00, 0xE8, 0x03, 0xFF, 0xFF, 0x00, 0x00, 0x21
  };
  uint8_t out[badge::PADS_LEN];
  badge::encodePads(raw1, 0x21, out);
  CHECK(memcmp(out, exp1, badge::PADS_LEN) == 0);

  const uint16_t raw2[badge::NUM_PADS] = {0x0102, 0x8000, 0x00FF, 0xFF00, 0x1234, 0xABCD};
  const uint8_t exp2[badge::PADS_LEN] = {
    0x02, 0x01, 0x00, 0x80, 0xFF, 0x00, 0x00, 0xFF, 0x34, 0x12, 0xCD, 0xAB, 0x3F
  };
  badge::encodePads(raw2, 0x3F, out);
  CHECK(memcmp(out, exp2, badge::PADS_LEN) == 0);
  endTest();
}

// P7 V5 / P3: "V5 encodeStatus(mode 2, connected 1, playing 0, muted 1, volume 127, secondsLeft 60) = 01 02 01 00 01 7F 3C 04"
void test_p7_v5_encode_status_vector() {
  beginTest("p7_v5_encode_status_vector");
  // SPEC-IDLE Q2/W5: version 2 and two idle bytes
  badge::Status st = {2, true, false, true, 127, 60, 5};
  const uint8_t exp[badge::STATUS_LEN] = {0x02, 0x02, 0x01, 0x00, 0x01, 0x7F, 0x3C, 0x07, 0x08, 0x05};
  uint8_t out[badge::STATUS_LEN];
  badge::encodeStatus(st, out);
  CHECK(memcmp(out, exp, badge::STATUS_LEN) == 0);
  endTest();
}

// S3: "encodeStatus follows P3 and reproduces V5; booleans encode as 0/1, volume above 127 encodes as 127, secondsLeft above 60 as 60, mode above 3 as 0."
void test_s3_encode_status_edge_clamping() {
  beginTest("s3_encode_status_edge_clamping");
  badge::Status st = {7, false, true, false, 200, 99, 0};
  const uint8_t exp1[badge::STATUS_LEN] = {0x02, 0x00, 0x00, 0x01, 0x00, 0x7F, 0x3C, 0x07, 0x08, 0x00};
  uint8_t out[badge::STATUS_LEN];
  badge::encodeStatus(st, out);
  CHECK(memcmp(out, exp1, badge::STATUS_LEN) == 0);

  st.mode = 255;
  st.connected = true;
  st.playing = true;
  st.muted = true;
  st.volume = 128;
  st.pairingSecondsLeft = 61;
  st.idleAnim = 200;  // SPEC-IDLE Q2: above 7 encodes as 0
  const uint8_t exp2[badge::STATUS_LEN] = {0x02, 0x00, 0x01, 0x01, 0x01, 0x7F, 0x3C, 0x07, 0x08, 0x00};
  badge::encodeStatus(st, out);
  CHECK(memcmp(out, exp2, badge::STATUS_LEN) == 0);

  st.mode = 6;
  st.volume = 0;
  st.pairingSecondsLeft = 0;
  st.idleAnim = 7;
  const uint8_t exp3[badge::STATUS_LEN] = {0x02, 0x06, 0x01, 0x01, 0x01, 0x00, 0x00, 0x07, 0x08, 0x07};
  badge::encodeStatus(st, out);
  CHECK(memcmp(out, exp3, badge::STATUS_LEN) == 0);
  endTest();
}

// S4: "toRendererConfig(defaults()) equals ledfx::defaultConfig()."
void test_s4_to_renderer_config_defaults() {
  beginTest("s4_to_renderer_config_defaults");
  ledfx::Config a = badge::toRendererConfig(badge::defaults());
  ledfx::Config b = ledfx::defaultConfig();
  CHECK(configEq(a, b));
  endTest();
}

// S4: "toRendererConfig: brightness, fallPxPerS, cometPxPerS, beatRatioX10 copy across; peakHoldMs = peakHold10ms * 10; classicColorMs = classicColor100ms * 100."
void test_s4_to_renderer_config_scaling() {
  beginTest("s4_to_renderer_config_scaling");
  badge::Settings s = badge::defaults();
  s.brightness = 8;
  s.fallPxPerS = 100;
  s.peakHold10ms = 200;
  s.cometPxPerS = 60;
  s.beatRatioX10 = 40;
  s.classicColor100ms = 100;
  ledfx::Config c = badge::toRendererConfig(s);
  CHECK(c.brightness == 8);
  CHECK(c.fallPxPerS == 100);
  CHECK(c.peakHoldMs == 2000);
  CHECK(c.cometPxPerS == 60);
  CHECK(c.beatRatioX10 == 40);
  CHECK(c.classicColorMs == 10000);

  s.peakHold10ms = 0;
  s.classicColor100ms = 3;
  c = badge::toRendererConfig(s);
  CHECK(c.peakHoldMs == 0);
  CHECK(c.classicColorMs == 300);
  endTest();
}

// S5: "PairingGate: closed after construction. ... close() closes it."
void test_s5_pairing_gate_initial_and_close() {
  beginTest("s5_pairing_gate_initial_and_close");
  badge::PairingGate gate;
  CHECK(!gate.isOpen(0));
  CHECK(gate.secondsLeft(0) == 0);
  CHECK(!gate.isOpen(12345));
  CHECK(gate.secondsLeft(12345) == 0);

  gate.open(1000);
  CHECK(gate.isOpen(1000));
  CHECK(gate.secondsLeft(1000) == 60);
  gate.close();
  CHECK(!gate.isOpen(1000));
  CHECK(gate.secondsLeft(1000) == 0);
  CHECK(!gate.isOpen(1001));
  endTest();
}

// S5: "open(t) then isOpen(t + d) is true for d < PAIR_WINDOW_MS and false for d >= PAIR_WINDOW_MS; secondsLeft(t) = 60, secondsLeft(t + 1) = 60, secondsLeft(t + 59001) = 1, secondsLeft(t + 59999) = 1, secondsLeft(t + 60000) = 0."
void test_s5_pairing_gate_exact_seconds_left() {
  beginTest("s5_pairing_gate_exact_seconds_left");
  badge::PairingGate gate;
  const uint32_t t = 50000u;
  gate.open(t);
  CHECK(gate.isOpen(t));
  CHECK(gate.secondsLeft(t) == 60);
  CHECK(gate.isOpen(t + 1));
  CHECK(gate.secondsLeft(t + 1) == 60);
  CHECK(gate.secondsLeft(t + 999) == 60);
  CHECK(gate.secondsLeft(t + 1000) == 59);
  CHECK(gate.secondsLeft(t + 59000) == 1);
  CHECK(gate.secondsLeft(t + 59001) == 1);
  CHECK(gate.isOpen(t + 59999));
  CHECK(gate.secondsLeft(t + 59999) == 1);

  // Re-open resets window from the new timestamp
  gate.open(t + 40000u);
  CHECK(gate.isOpen(t + 70000u));
  CHECK(gate.secondsLeft(t + 70000u) == 30);
  CHECK(gate.isOpen(t + 99999u));
  CHECK(gate.secondsLeft(t + 99999u) == 1);
  CHECK(!gate.isOpen(t + 100000u));
  CHECK(gate.secondsLeft(t + 100000u) == 0);

  // Fresh open to test exact 60000 cutoff
  gate.open(t);
  CHECK(!gate.isOpen(t + 60000u));
  CHECK(gate.secondsLeft(t + 60000u) == 0);
  CHECK(!gate.isOpen(t + 60001u));
  endTest();
}

// S5: "isOpen: clears itself once observed expired (cannot reopen on wrap) ... Works across the 2^32 wrap."
void test_s5_pairing_gate_wrap_and_no_reopen() {
  beginTest("s5_pairing_gate_wrap_and_no_reopen");
  badge::PairingGate gate;
  const uint32_t t0 = 0xFFFF8000u; // 32768 ms before 2^32
  gate.open(t0);
  CHECK(gate.isOpen(0xFFFFFFFFu));
  CHECK(gate.secondsLeft(0xFFFFFFFFu) == 28);
  CHECK(gate.isOpen(0x00000000u));
  CHECK(gate.secondsLeft(0x00000000u) == 28);
  CHECK(gate.isOpen(0x00006A5Fu)); // 59999 ms elapsed
  CHECK(gate.secondsLeft(0x00006A5Fu) == 1);
  CHECK(!gate.isOpen(0x00006A60u)); // 60000 ms elapsed -> expired & cleared
  CHECK(gate.secondsLeft(0x00006A60u) == 0);
  // Cannot reopen when nowMs later reaches t0 again
  CHECK(!gate.isOpen(t0));
  CHECK(gate.secondsLeft(t0) == 0);

  // Also test with offset 0xFFFF0000 (expires before wrap, stays closed at 0 and after wrap)
  const uint32_t t1 = 0xFFFF0000u;
  gate.open(t1);
  CHECK(gate.isOpen(t1 + 59999u));
  CHECK(gate.secondsLeft(t1 + 59999u) == 1);
  CHECK(!gate.isOpen(t1 + 60000u));
  CHECK(!gate.isOpen(0x00000000u));
  CHECK(!gate.isOpen(t1));
  endTest();
}

// C1: "Config defaultConfig(); // {255, 25, 600, 20, 15, 1500} ... setConfig/config ... A new Renderer uses defaultConfig()."
void test_c1_default_config_and_roundtrip() {
  beginTest("c1_default_config_and_roundtrip");
  ledfx::Config def = ledfx::defaultConfig();
  CHECK(def.brightness == 255);
  CHECK(def.fallPxPerS == 25);
  CHECK(def.peakHoldMs == 600);
  CHECK(def.cometPxPerS == 20);
  CHECK(def.beatRatioX10 == 15);
  CHECK(def.classicColorMs == 1500);

  ledfx::Renderer r(123);
  CHECK(configEq(r.config(), def));

  ledfx::Config custom = {128, 50, 1200, 35, 22, 800};
  r.setConfig(custom);
  CHECK(configEq(r.config(), custom));
  endTest();
}

// SPEC-IDLE E8: the idle BREATHE frame at idle time t (speed 1.0)
static ledfx::Rgb idleBreatheAt(uint32_t t) {
  uint32_t p = t % 3000u, d = p < 3000u - p ? p : 3000u - p;
  uint32_t k = 16u + (239u * d + 750u) / 1500u;
  ledfx::Rgb w = ledfx::wheel((uint8_t)((t / 64u) & 255u));
  return ledfx::Rgb{(uint8_t)(w.r * k / 255u), (uint8_t)(w.g * k / 255u), (uint8_t)(w.b * k / 255u)};
}

// C1: "setConfig takes effect from the next render; it does not reset any animation state."
// (Amended for SPEC-IDLE: the paused picture is now the idle animation, so continuity is shown with idle BREATHE.)
void test_c1_set_config_preserves_state() {
  beginTest("c1_set_config_preserves_state");
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];
  ledfx::Config c0 = ledfx::defaultConfig();
  c0.idleAnim = ledfx::IDLE_BREATHE;
  r.setConfig(c0);
  r.render(makeIn(0, 0, 0, true, false, false, 64), out);
  r.render(makeIn(1000, 0, 0, true, false, false, 64), out);
  CHECK(allPixelsEq(out, idleBreatheAt(1000)));

  ledfx::Config cfg = c0;
  cfg.fallPxPerS = 10;
  cfg.classicColorMs = 300;
  r.setConfig(cfg);
  // Next render at 1900 ms (dt 900): the idle clock continues to 1900
  r.render(makeIn(1900, 0, 0, true, false, false, 64), out);
  CHECK(allPixelsEq(out, idleBreatheAt(1900)));

  // Also check L is preserved across setConfig in GRADIENT
  cfg.peakHoldMs = 2000;
  r.setConfig(cfg);
  r.render(makeIn(2100, 32767, 0, true, true, false, 64), out); // L = 2048
  cfg.fallPxPerS = 10;
  r.setConfig(cfg);
  // After 200 ms: L = 2048 - 10 * 256 * 200 / 1000 = 1536 (pixels 0..5 lit, 6 off, 7 peak dot)
  r.render(makeIn(2300, 0, 0, true, true, false, 64), out);
  CHECK(out[5].r + out[5].g > 0);
  CHECK(rgbEq(out[6], ledfx::Rgb{0, 0, 0}));
  CHECK(rgbEq(out[7], ledfx::Rgb{85, 85, 85}));
  endTest();
}

// C1 / R12: "fallPxPerS replaces FALL_PX_PER_S" "L = max(T, L - fallPxPerS * 256 * dt / 1000)"
void test_c1_fall_px_per_s_gradient_timing() {
  beginTest("c1_fall_px_per_s_gradient_timing");
  ledfx::Rgb out[ledfx::NUM_LEDS];

  // Speed 10 px/s: 100 ms drops 256 (1 pixel); 400 ms -> L=1024 (0..3 lit); 800 ms -> L=0
  {
    ledfx::Renderer r(7);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.fallPxPerS = 10;
    cfg.peakHoldMs = 2000;
    r.setConfig(cfg);
    r.render(makeIn(0, 32767, 0, true, true, false, 64), out);
    for (uint32_t t = 100; t <= 400; t += 100) {
      r.render(makeIn(t, 0, 0, true, true, false, 64), out);
    }
    for (int i = 0; i < 4; ++i) CHECK(out[i].r + out[i].g > 0);
    for (int i = 4; i < 7; ++i) CHECK(rgbEq(out[i], ledfx::Rgb{0, 0, 0}));
    CHECK(rgbEq(out[7], ledfx::Rgb{85, 85, 85}));

    for (uint32_t t = 500; t <= 800; t += 100) {
      r.render(makeIn(t, 0, 0, true, true, false, 64), out);
    }
    for (int i = 0; i < 7; ++i) CHECK(rgbEq(out[i], ledfx::Rgb{0, 0, 0}));
    CHECK(rgbEq(out[7], ledfx::Rgb{85, 85, 85}));
  }

  // Speed 100 px/s: 40 ms drops 1024 (4 pixels); 80 ms -> L=0
  {
    ledfx::Renderer r(7);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.fallPxPerS = 100;
    cfg.peakHoldMs = 2000;
    r.setConfig(cfg);
    r.render(makeIn(0, 32767, 0, true, true, false, 64), out);
    r.render(makeIn(40, 0, 0, true, true, false, 64), out);
    for (int i = 0; i < 4; ++i) CHECK(out[i].r + out[i].g > 0);
    for (int i = 4; i < 7; ++i) CHECK(rgbEq(out[i], ledfx::Rgb{0, 0, 0}));
    r.render(makeIn(80, 0, 0, true, true, false, 64), out);
    for (int i = 0; i < 7; ++i) CHECK(rgbEq(out[i], ledfx::Rgb{0, 0, 0}));
    CHECK(rgbEq(out[7], ledfx::Rgb{85, 85, 85}));
  }
  endTest();
}

// C1 / R13 / A2: "peakHoldMs replaces PEAK_HOLD_MS" "When held >= peakHoldMs: K = max(-1, Kheld - 1 - (held - peakHoldMs) / PEAK_FALL_MS)"
void test_c1_peak_hold_ms_timing() {
  beginTest("c1_peak_hold_ms_timing");
  ledfx::Rgb out[ledfx::NUM_LEDS];
  const ledfx::Rgb peakDot = {85, 85, 85};
  const ledfx::Rgb off = {0, 0, 0};

  // peakHoldMs = 200
  {
    ledfx::Renderer r(1);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.fallPxPerS = 100; // empties L in 100 ms
    cfg.peakHoldMs = 200;
    r.setConfig(cfg);
    r.render(makeIn(0, 32767, 0, true, true, false, 64), out);
    r.render(makeIn(100, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[7], peakDot));
    r.render(makeIn(199, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[7], peakDot));
    r.render(makeIn(200, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[7], off));
    CHECK(rgbEq(out[6], peakDot));
    r.render(makeIn(280, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[6], off));
    CHECK(rgbEq(out[5], peakDot));
  }

  // peakHoldMs = 1200
  {
    ledfx::Renderer r(1);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.fallPxPerS = 100;
    cfg.peakHoldMs = 1200;
    r.setConfig(cfg);
    r.render(makeIn(0, 32767, 0, true, true, false, 64), out);
    r.render(makeIn(100, 0, 0, true, true, false, 64), out);
    r.render(makeIn(1100, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[7], peakDot));
    r.render(makeIn(1200, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[7], off));
    CHECK(rgbEq(out[6], peakDot));
  }

  // peakHoldMs = 0
  {
    ledfx::Renderer r(1);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.fallPxPerS = 100;
    cfg.peakHoldMs = 0;
    r.setConfig(cfg);
    r.render(makeIn(0, 32767, 0, true, true, false, 64), out);
    r.render(makeIn(100, 0, 0, true, true, false, 64), out);
    // held = 100 >= 0 -> K = 7 - 1 - 100/80 = 5
    CHECK(rgbEq(out[7], off));
    CHECK(rgbEq(out[6], off));
    CHECK(rgbEq(out[5], peakDot));
  }
  endTest();
}

// C1 / R16: "cometPxPerS replaces COMET_SPEED_PX_PER_S" "Every live comet moves pos += cometPxPerS * dt / 1000.0; a comet with pos - 3 > NUM_LEDS - 1 is removed."
void test_c1_comet_px_per_s_travel() {
  beginTest("c1_comet_px_per_s_travel");
  ledfx::Rgb out[ledfx::NUM_LEDS];
  const ledfx::Rgb off = {0, 0, 0};

  // cometPxPerS = 8: dt = 500 -> pos = 4.0 -> pixels 1..4 lit
  {
    ledfx::Renderer r(9);
    r.setMode(ledfx::MODE_COMET);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.cometPxPerS = 8;
    r.setConfig(cfg);
    r.render(makeIn(0, 0, 5000, true, true, false, 64), out);
    CHECK(out[0].r + out[0].g + out[0].b > 0);
    for (int i = 1; i < ledfx::NUM_LEDS; ++i) CHECK(rgbEq(out[i], off));

    r.render(makeIn(500, 0, 0, true, true, false, 64), out);
    CHECK(rgbEq(out[0], off));
    for (int i = 1; i <= 4; ++i) CHECK(out[i].r + out[i].g + out[i].b > 0);
    for (int i = 5; i < ledfx::NUM_LEDS; ++i) CHECK(rgbEq(out[i], off));
  }

  // cometPxPerS = 40: dt = 125 -> pos = 5.0 -> pixels 2..5 lit; +150 ms -> pos = 11.0 (removed)
  {
    ledfx::Renderer r(9);
    r.setMode(ledfx::MODE_COMET);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.cometPxPerS = 40;
    r.setConfig(cfg);
    r.render(makeIn(0, 0, 5000, true, true, false, 64), out);
    r.render(makeIn(125, 0, 0, true, true, false, 64), out);
    for (int i = 0; i <= 1; ++i) CHECK(rgbEq(out[i], off));
    for (int i = 2; i <= 5; ++i) CHECK(out[i].r + out[i].g + out[i].b > 0);
    for (int i = 6; i < ledfx::NUM_LEDS; ++i) CHECK(rgbEq(out[i], off));

    r.render(makeIn(275, 0, 0, true, true, false, 64), out);
    CHECK(allPixelsEq(out, off));
  }
  endTest();
}

// C1 / R14 / A3: "classicColorMs replaces CLASSIC_COLOR_MS" "The colour timer accumulates dt; when it is >= classicColorMs a new C is picked"
void test_c1_classic_color_ms_period() {
  beginTest("c1_classic_color_ms_period");
  ledfx::Rgb out[ledfx::NUM_LEDS];

  // Period 400 ms: unchanged across 100..300 ms, changes across multiple 400 ms periods
  ledfx::Renderer rFast(42);
  rFast.setMode(ledfx::MODE_CLASSIC);
  ledfx::Config cfgFast = ledfx::defaultConfig();
  cfgFast.classicColorMs = 400;
  rFast.setConfig(cfgFast);

  rFast.render(makeIn(0, 32767, 0, true, true, false, 64), out);
  ledfx::Rgb c0 = out[0];
  CHECK(allPixelsEq(out, c0));
  for (uint32_t t = 100; t <= 300; t += 100) {
    rFast.render(makeIn(t, 32767, 0, true, true, false, 64), out);
    CHECK(allPixelsEq(out, c0));
  }
  bool changed = false;
  for (uint32_t t = 400; t <= 2400; t += 400) {
    rFast.render(makeIn(t, 32767, 0, true, true, false, 64), out);
    CHECK(allPixelsEq(out, out[0]));
    if (!rgbEq(out[0], c0)) changed = true;
    ledfx::Rgb picked = out[0];
    rFast.render(makeIn(t + 200, 32767, 0, true, true, false, 64), out);
    CHECK(allPixelsEq(out, picked));
  }
  CHECK(changed);

  // Period 3000 ms with same seed: stays c0 through 2800 ms
  ledfx::Renderer rSlow(42);
  rSlow.setMode(ledfx::MODE_CLASSIC);
  ledfx::Config cfgSlow = ledfx::defaultConfig();
  cfgSlow.classicColorMs = 3000;
  rSlow.setConfig(cfgSlow);
  rSlow.render(makeIn(0, 32767, 0, true, true, false, 64), out);
  CHECK(allPixelsEq(out, c0));
  for (uint32_t t = 400; t <= 2800; t += 400) {
    rSlow.render(makeIn(t, 32767, 0, true, true, false, 64), out);
    CHECK(allPixelsEq(out, c0));
  }
  endTest();
}

// C1 / R16: "beatRatioX10 replaces BEAT_RATIO (ratio = beatRatioX10 / 10.0f)" "beat = in.bassPeak >= BEAT_MIN and in.bassPeak > avg * ratio and ..."
void test_c1_beat_ratio_x10_threshold() {
  beginTest("c1_beat_ratio_x10_threshold");
  ledfx::Rgb out[ledfx::NUM_LEDS];
  const ledfx::Rgb off = {0, 0, 0};

  // Drive avg to 1000.0f with no live comets at t = 2000, then test bassPeak = 1800 at t = 2200
  auto runWithRatio = [&](uint8_t ratioX10, ledfx::Rgb outAt2200[ledfx::NUM_LEDS]) {
    ledfx::Renderer r(55);
    r.setMode(ledfx::MODE_COMET);
    ledfx::Config cfg = ledfx::defaultConfig();
    cfg.beatRatioX10 = ratioX10;
    r.setConfig(cfg);
    r.render(makeIn(0, 0, 0, true, true, false, 64), out);       // dt=0, avg=0
    r.render(makeIn(1000, 0, 1000, true, true, false, 64), out); // beat spawns; avg becomes 1000
    r.render(makeIn(2000, 0, 1000, true, true, false, 64), out); // no beat (1000 <= 1000*ratio); comet gone; avg=1000
    CHECK(allPixelsEq(out, off));
    r.render(makeIn(2200, 0, 1800, true, true, false, 64), outAt2200);
  };

  ledfx::Rgb out15[ledfx::NUM_LEDS];
  ledfx::Rgb out20[ledfx::NUM_LEDS];
  runWithRatio(15, out15); // 1800 > 1500 -> beat!
  runWithRatio(20, out20); // 1800 <= 2000 -> no beat!
  CHECK(out15[0].r + out15[0].g + out15[0].b > 0);
  CHECK(allPixelsEq(out20, off));
  endTest();
}

// C1: "fallPxPerS, cometPxPerS, beatRatioX10 and classicColorMs of 0 are treated as 1, so nothing divides by zero or stalls."
void test_c1_zero_fields_safe_as_one() {
  beginTest("c1_zero_fields_safe_as_one");
  ledfx::Renderer r0(77);
  ledfx::Renderer r1(77);
  ledfx::Config c0 = {255, 0, 0, 0, 0, 0};
  ledfx::Config c1 = {255, 1, 0, 1, 1, 1};
  r0.setConfig(c0);
  r1.setConfig(c1);

  uint32_t t = 0;
  const uint32_t dts[4] = {0, 50, 200, 1000};
  for (int m = 0; m < ledfx::MODE_COUNT; ++m) {
    r0.setMode(m);
    r1.setMode(m);
    for (int step = 0; step < 8; ++step) {
      t += dts[step % 4];
      uint16_t peak = (step % 2 == 0) ? 20000 : 0;
      uint16_t bass = (step % 3 == 0) ? 8000 : 0;
      ledfx::Inputs in = makeIn(t, peak, bass, true, true, false, 64);
      ledfx::Rgb out0[ledfx::NUM_LEDS], out1[ledfx::NUM_LEDS];
      r0.render(in, out0);
      r1.render(in, out1);
      CHECK(checkR1(out0));
      CHECK(frameEq(out0, out1));
    }
  }
  endTest();
}

// C2 / R1: "Brightness: after the whole frame is drawn (and after R1's limit), every channel = channel * brightness / 255 (integer). At 255 the output is unchanged."
void test_c2_brightness_255_mixed_run() {
  beginTest("c2_brightness_255_mixed_run");
  ledfx::Renderer rDef(31415u);
  ledfx::Renderer r255(31415u);
  r255.setConfig(ledfx::defaultConfig());

  ledfx::Rgb a[ledfx::NUM_LEDS], b[ledfx::NUM_LEDS];
  uint32_t rng = 0x13579BDFu;
  uint32_t t = 0;
  for (int step = 0; step < 120; ++step) {
    t += (nextRand(rng) % 250u);
    if (step % 15 == 0) { rDef.nextMode(t); r255.nextMode(t); }
    if (step % 23 == 0) { rDef.notify(ledfx::EVENT_VOLUME, t); r255.notify(ledfx::EVENT_VOLUME, t); }
    if (step % 37 == 0) { rDef.notify(ledfx::EVENT_MUTE, t); r255.notify(ledfx::EVENT_MUTE, t); }
    ledfx::Inputs in = makeIn(
      t,
      (uint16_t)(nextRand(rng) % 32768u),
      (uint16_t)(nextRand(rng) % 32768u),
      (step % 19) != 0,
      (step % 11) != 0,
      (step % 17) == 0,
      (uint8_t)(nextRand(rng) % 128u));
    rDef.render(in, a);
    r255.render(in, b);
    CHECK(checkR1(a));
    CHECK(frameEq(a, b));
  }
  endTest();
}

// C2 / R1: "every channel = channel * brightness / 255 (integer)" "R1 Every output pixel has r + g + b <= MAX_PIXEL_SUM (255)"
void test_c2_brightness_128_halves_channels() {
  beginTest("c2_brightness_128_halves_channels");
  ledfx::Renderer r255(999u);
  ledfx::Renderer r128(999u);
  ledfx::Config cfg = ledfx::defaultConfig();
  cfg.brightness = 128;
  r128.setConfig(cfg);

  uint32_t rng = 0x2468ACE0u;
  uint32_t t = 0;
  for (int step = 0; step < 120; ++step) {
    t += (nextRand(rng) % 200u);
    if (step == 10) { r255.setPairing(true); r128.setPairing(true); }
    if (step == 20) { r255.notify(ledfx::EVENT_BONDED, t); r128.notify(ledfx::EVENT_BONDED, t); }
    if (step == 35) { r255.setPairing(false); r128.setPairing(false); }
    if (step % 12 == 0) { r255.nextMode(t); r128.nextMode(t); }
    if (step % 29 == 0) { r255.notify(ledfx::EVENT_VOLUME, t); r128.notify(ledfx::EVENT_VOLUME, t); }

    ledfx::Inputs in = makeIn(
      t,
      (uint16_t)(nextRand(rng) % 32768u),
      (uint16_t)(nextRand(rng) % 32768u),
      (step % 13) != 0,
      (step % 9) != 0,
      (step % 14) == 0,
      (uint8_t)(nextRand(rng) % 128u));
    ledfx::Rgb o255[ledfx::NUM_LEDS], o128[ledfx::NUM_LEDS];
    r255.render(in, o255);
    r128.render(in, o128);
    CHECK(checkR1(o128));
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      CHECK(o128[i].r == (uint8_t)((int)o255[i].r * 128 / 255));
      CHECK(o128[i].g == (uint8_t)((int)o255[i].g * 128 / 255));
      CHECK(o128[i].b == (uint8_t)((int)o255[i].b * 128 / 255));
    }
  }
  endTest();
}

// C2 / R1: "every channel = channel * brightness / 255 (integer)"
void test_c2_brightness_8_and_0() {
  beginTest("c2_brightness_8_and_0");
  ledfx::Renderer r255(11u), r8(11u), r0(11u);
  ledfx::Config c8 = ledfx::defaultConfig(); c8.brightness = 8;
  ledfx::Config c0 = ledfx::defaultConfig(); c0.brightness = 0;
  r8.setConfig(c8);
  r0.setConfig(c0);

  const ledfx::Rgb black = {0, 0, 0};
  for (uint32_t t = 0; t <= 1000; t += 250) {
    ledfx::Inputs in = makeIn(t, 32767, 10000, true, true, false, 127);
    ledfx::Rgb o255[ledfx::NUM_LEDS], o8[ledfx::NUM_LEDS], o0[ledfx::NUM_LEDS];
    r255.render(in, o255);
    r8.render(in, o8);
    r0.render(in, o0);
    CHECK(checkR1(o8));
    CHECK(allPixelsEq(o0, black));
    for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
      CHECK(o8[i].r == (uint8_t)((int)o255[i].r * 8 / 255));
      CHECK(o8[i].g == (uint8_t)((int)o255[i].g * 8 / 255));
      CHECK(o8[i].b == (uint8_t)((int)o255[i].b * 8 / 255));
    }
  }
  endTest();
}

// C3 / C4 / R11: "Add EVENT_BONDED to enum Event (value 3)" "0a. An overlay from EVENT_BONDED is active (R11 timing) -> every pixel (0, 120, 0)."
void test_c3_c4_event_bonded_disconnected() {
  beginTest("c3_c4_event_bonded_disconnected");
  CHECK((int)ledfx::EVENT_BONDED == 3);
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];
  const ledfx::Rgb green = {0, 120, 0};

  r.notify(ledfx::EVENT_BONDED, 1000);
  r.render(makeIn(1000, 0, 0, false, false, false, 0), out);
  CHECK(allPixelsEq(out, green));
  r.render(makeIn(1000 + ledfx::OVERLAY_MS - 1, 0, 0, false, false, false, 0), out);
  CHECK(allPixelsEq(out, green));

  // Expired at OVERLAY_MS: falls through to IDLE (SPEC-IDLE D5; default cycle starts with RAINBOW).
  // dt was 0, then 1199 clamped to 1000 (R5), then 1: idle time 1001 -> pixel 0 = wheel(1001 / 16 = 62)
  r.render(makeIn(1000 + ledfx::OVERLAY_MS, 0, 0, false, false, false, 0), out);
  CHECK(!allPixelsEq(out, green));
  CHECK(rgbEq(out[0], ledfx::wheel(62)));
  endTest();
}

// C4 / A12: "Once a render observes an overlay expired (in.nowMs - t >= OVERLAY_MS), the overlay is cleared, so it cannot reappear when nowMs wraps around 2^32."
void test_c3_c4_event_bonded_expiry_no_wrap_reappear() {
  beginTest("c3_c4_event_bonded_expiry_no_wrap_reappear");
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];
  const ledfx::Rgb green = {0, 120, 0};
  const uint32_t t0 = 0xFFFFFA00u;

  r.notify(ledfx::EVENT_BONDED, t0);
  r.render(makeIn(t0, 0, 0, false, false, false, 0), out);
  CHECK(allPixelsEq(out, green));

  // Observed expired
  r.render(makeIn(t0 + ledfx::OVERLAY_MS, 0, 0, false, false, false, 0), out);
  CHECK(!allPixelsEq(out, green));

  // Advance around wrap back to t0; cleared overlay must not reappear
  r.render(makeIn(0x7FFFF000u, 0, 0, false, false, false, 0), out);
  r.render(makeIn(t0, 0, 0, false, false, false, 0), out);
  CHECK(!allPixelsEq(out, green));
  endTest();
}

// C3 / C4: "0b. Pairing is open -> PAIRING: a phase accumulator advances by dt modulo 1000 (every render, per R5); d = phase <= 500 ? phase : 1000 - phase; k = 10 + (d * 110 + 250) / 500; every pixel (0, 0, k)."
void test_c3_c4_pairing_pulse_shape() {
  beginTest("c3_c4_pairing_pulse_shape");
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.setPairing(true);
  r.render(makeIn(0, 0, 0, true, false, false, 0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 10})); // phase 0 -> k=10

  for (uint32_t t = 1; t <= 1000; ++t) {
    r.render(makeIn(t, 0, 0, true, false, false, 0), out);
    uint32_t phase = t % 1000u;
    uint32_t d = phase <= 500u ? phase : 1000u - phase;
    uint8_t k = (uint8_t)(10u + (d * 110u + 250u) / 500u);
    CHECK(k >= 10 && k <= 120);
    CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, k}));
    if (phase == 500u) CHECK(k == 120);
    if (phase == 0u) CHECK(k == 10);
  }

  r.render(makeIn(1500, 0, 0, true, false, false, 0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120})); // phase 500
  endTest();
}

// C4: "0b. Pairing is open -> PAIRING ... Then R8's steps 1-5 unchanged"
void test_c4_pairing_precedence_and_restore() {
  beginTest("c4_pairing_precedence_and_restore");
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.setPairing(true);
  // Pairing beats IDLE (SPEC-IDLE D5; connected from the first render, so no link flash)
  r.render(makeIn(0, 0, 0, true, false, false, 0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 10}));

  // Pairing beats overlays (EVENT_VOLUME / EVENT_MODE)
  r.notify(ledfx::EVENT_VOLUME, 100);
  r.render(makeIn(500, 0, 0, true, true, false, 127), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));

  // setPairing(false) restores active overlay (500 - 100 = 400 < 1200)
  r.setPairing(false);
  r.render(makeIn(500, 0, 0, true, true, false, 127), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{70, 70, 70}));

  // After overlay expires, MUTED is shown; setPairing(true) overrides MUTED; setPairing(false) restores MUTED
  r.render(makeIn(1400, 0, 0, true, false, true, 64), out);
  CHECK(rgbEq(out[0], ledfx::Rgb{40, 0, 0}));
  CHECK(rgbEq(out[1], ledfx::Rgb{0, 0, 0}));

  r.setPairing(true);
  r.render(makeIn(1500, 0, 0, true, false, true, 64), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));

  r.setPairing(false);
  r.render(makeIn(1500, 0, 0, true, false, true, 64), out);
  CHECK(rgbEq(out[0], ledfx::Rgb{40, 0, 0}));
  CHECK(rgbEq(out[1], ledfx::Rgb{0, 0, 0}));

  // Disconnecting with pairing closed -> LINK_DOWN flash (SPEC-IDLE D4/D5), then IDLE after 1000 ms
  r.render(makeIn(1500, 0, 0, false, false, false, 0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));
  r.render(makeIn(2500, 0, 0, false, false, false, 0), out);
  CHECK(rgbEq(out[0], ledfx::wheel((uint8_t)(2500 / 16))));
  endTest();
}

// C4: "0a. An overlay from EVENT_BONDED is active -> every pixel (0, 120, 0). 0b. Pairing is open -> PAIRING"
void test_c4_bonded_beats_pairing() {
  beginTest("c4_bonded_beats_pairing");
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  r.setPairing(true);
  r.notify(ledfx::EVENT_BONDED, 100);
  r.render(makeIn(500, 0, 0, false, false, false, 0), out);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 120, 0}));

  // Once EVENT_BONDED expires at 1300, PAIRING resumes
  r.render(makeIn(1300, 0, 0, false, false, false, 0), out);
  // director: the first render (t=500) has dt = 0, so the pairing phase is 0 there and 800 at t=1300
  uint32_t d = 200;
  uint8_t k = (uint8_t)(10u + (d * 110u + 250u) / 500u);
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, k}));
  endTest();
}

// C4 / R5: "a phase accumulator advances by dt modulo 1000 (every render, per R5)" "All animation state advances by dt on EVERY render call, whatever is displayed"
void test_c4_r5_hidden_state_during_pairing() {
  beginTest("c4_r5_hidden_state_during_pairing");
  ledfx::Renderer r(1);
  ledfx::Rgb out[ledfx::NUM_LEDS];

  // Pairing phase advances while pairing is closed
  r.render(makeIn(0, 32767, 0, true, true, false, 64), out);
  r.render(makeIn(500, 0, 0, true, true, false, 64), out);
  r.setPairing(true);
  r.render(makeIn(500, 0, 0, true, true, false, 64), out); // dt = 0 -> phase 500
  CHECK(allPixelsEq(out, ledfx::Rgb{0, 0, 120}));

  // L empties while pairing is shown (400 ms at 25 px/s drops 2560 > 2048)
  r.render(makeIn(500, 32767, 0, true, true, false, 64), out); // L = 2048
  r.render(makeIn(900, 0, 0, true, true, false, 64), out);     // L drops to 0 while pairing
  r.setPairing(false);
  r.render(makeIn(900, 0, 0, true, true, false, 64), out);
  for (int i = 0; i < 7; ++i) CHECK(rgbEq(out[i], ledfx::Rgb{0, 0, 0}));
  CHECK(rgbEq(out[7], ledfx::Rgb{85, 85, 85})); // peak dot still held (400 < 600)
  endTest();
}

// C5 / R3: "R4 wrap invariance and R3 determinism must also hold for setConfig/setPairing calls."
void test_c5_determinism_with_config_and_pairing() {
  beginTest("c5_determinism_with_config_and_pairing");
  ledfx::Renderer r1(0x87654321u), r2(0x87654321u);
  uint32_t rng = 0x55AA33CCu;
  uint32_t t = 0;

  for (int step = 0; step < 80; ++step) {
    t += (nextRand(rng) % 180u);
    if (step % 11 == 0) {
      ledfx::Config cfg = {
        randRange(rng, 8, 255),
        randRange(rng, 5, 100),
        (uint16_t)(randRange(rng, 0, 200) * 10u),
        randRange(rng, 5, 60),
        randRange(rng, 11, 40),
        (uint16_t)(randRange(rng, 3, 100) * 100u)
      };
      r1.setConfig(cfg);
      r2.setConfig(cfg);
    }
    if (step % 13 == 0) {
      bool open = (step % 26 == 0);
      r1.setPairing(open);
      r2.setPairing(open);
    }
    if (step % 9 == 0) { r1.nextMode(t); r2.nextMode(t); }
    if (step % 21 == 0) { r1.notify(ledfx::EVENT_BONDED, t); r2.notify(ledfx::EVENT_BONDED, t); }
    if (step % 17 == 0) { r1.notify(ledfx::EVENT_VOLUME, t); r2.notify(ledfx::EVENT_VOLUME, t); }

    ledfx::Inputs in = makeIn(
      t,
      (uint16_t)(nextRand(rng) % 32768u),
      (uint16_t)(nextRand(rng) % 32768u),
      (step % 10) != 0,
      (step % 7) != 0,
      (step % 15) == 0,
      (uint8_t)(nextRand(rng) % 128u));
    ledfx::Rgb o1[ledfx::NUM_LEDS], o2[ledfx::NUM_LEDS];
    r1.render(in, o1);
    r2.render(in, o2);
    CHECK(frameEq(o1, o2));
  }
  endTest();
}

// C5 / R4: "Adding the same constant (mod 2^32) to every nowMs passed in ... gives identical output, including across the 2^32 wrap." "must also hold for setConfig/setPairing calls."
void test_c5_wrap_invariance_with_config_and_pairing() {
  beginTest("c5_wrap_invariance_with_config_and_pairing");
  const uint32_t offset = 0xFFFFFC00u; // crosses 2^32 after 1024 ms
  ledfx::Renderer r1(0x12345678u), r2(0x12345678u);

  uint32_t rng = 0xA5A55A5Au;
  uint32_t t = 100;
  for (int step = 0; step < 80; ++step) {
    t += (nextRand(rng) % 120u);
    uint32_t tw = t + offset;

    if (step == 5) {
      ledfx::Config cfg = {180, 40, 300, 30, 18, 600};
      r1.setConfig(cfg);
      r2.setConfig(cfg);
    }
    if (step == 8) { r1.setPairing(true); r2.setPairing(true); }
    if (step == 18) { r1.notify(ledfx::EVENT_BONDED, t); r2.notify(ledfx::EVENT_BONDED, tw); }
    if (step == 30) { r1.setPairing(false); r2.setPairing(false); }
    if (step == 35) { r1.nextMode(t); r2.nextMode(tw); }
    if (step == 45) { r1.prevMode(t); r2.prevMode(tw); }
    if (step == 55) { r1.notify(ledfx::EVENT_VOLUME, t); r2.notify(ledfx::EVENT_VOLUME, tw); }
    if (step % 16 == 0) {
      int m = (step / 16) % ledfx::MODE_COUNT;
      r1.setMode(m);
      r2.setMode(m);
    }

    uint16_t peak = (uint16_t)(nextRand(rng) % 32768u);
    uint16_t bass = (uint16_t)(nextRand(rng) % 32768u);
    bool conn = (step % 14) != 0;
    bool play = (step % 9) != 0;
    bool mute = (step % 22) == 0;
    uint8_t vol = (uint8_t)(nextRand(rng) % 128u);

    ledfx::Rgb o1[ledfx::NUM_LEDS], o2[ledfx::NUM_LEDS];
    r1.render(makeIn(t, peak, bass, conn, play, mute, vol), o1);
    r2.render(makeIn(tw, peak, bass, conn, play, mute, vol), o2);
    CHECK(frameEq(o1, o2));
  }
  endTest();
}

}  // namespace

int main() {
  test_defaults_and_equal();
  test_p7_v1_encode_defaults();
  test_p7_v2_decode_clamp_and_reencode();
  test_p7_v3_decode_errors_and_unchanged();
  test_p4_clamp_mode();
  test_p4_clamp_brightness();
  test_p4_clamp_fall_px_per_s();
  test_p4_clamp_peak_hold_10ms();
  test_p4_clamp_comet_px_per_s();
  test_p4_clamp_beat_ratio_x10();
  test_p4_clamp_classic_color_100ms();
  test_p4_clamp_vol_step();
  test_p4_clamp_touch_thresholds();
  test_p4_clamp_touch_hysteresis();
  test_p7_v6_decode_v1_and_random_roundtrip();
  test_p7_v4_encode_pads_and_endianness();
  test_p7_v5_encode_status_vector();
  test_s3_encode_status_edge_clamping();
  test_s4_to_renderer_config_defaults();
  test_s4_to_renderer_config_scaling();
  test_s5_pairing_gate_initial_and_close();
  test_s5_pairing_gate_exact_seconds_left();
  test_s5_pairing_gate_wrap_and_no_reopen();
  test_c1_default_config_and_roundtrip();
  test_c1_set_config_preserves_state();
  test_c1_fall_px_per_s_gradient_timing();
  test_c1_peak_hold_ms_timing();
  test_c1_comet_px_per_s_travel();
  test_c1_classic_color_ms_period();
  test_c1_beat_ratio_x10_threshold();
  test_c1_zero_fields_safe_as_one();
  test_c2_brightness_255_mixed_run();
  test_c2_brightness_128_halves_channels();
  test_c2_brightness_8_and_0();
  test_c3_c4_event_bonded_disconnected();
  test_c3_c4_event_bonded_expiry_no_wrap_reappear();
  test_c3_c4_pairing_pulse_shape();
  test_c4_pairing_precedence_and_restore();
  test_c4_bonded_beats_pairing();
  test_c4_r5_hidden_state_during_pairing();
  test_c5_determinism_with_config_and_pairing();
  test_c5_wrap_invariance_with_config_and_pairing();

  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed > 0 ? 1 : 0;
}
