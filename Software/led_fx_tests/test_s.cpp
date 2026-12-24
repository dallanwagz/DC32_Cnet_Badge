#include <stdio.h>
#include <string.h>
#include "badge_settings.h"

static int g_failures = 0;
static int g_checks = 0;
static const char *g_test = "";

#define CHECK(cond, msg)                                                   \
  do {                                                                     \
    ++g_checks;                                                            \
    if (!(cond)) {                                                         \
      ++g_failures;                                                        \
      printf("FAIL %s: %s (line %d)\n", g_test, (msg), __LINE__);          \
    }                                                                      \
  } while (0)

static void beginTest(const char *name) { g_test = name; }

static void hexDump(const uint8_t *d, size_t n, char *out) {
  static const char *digits = "0123456789ABCDEF";
  for (size_t i = 0; i < n; ++i) {
    out[i * 2] = digits[(d[i] >> 4) & 0xF];
    out[i * 2 + 1] = digits[d[i] & 0xF];
  }
  out[n * 2] = '\0';
}

static bool hexEq(const uint8_t *d, size_t n, const char *expected) {
  char buf[128];
  hexDump(d, n, buf);
  return strcmp(buf, expected) == 0;
}

static size_t parseHex(const char *hex, uint8_t *out, size_t cap) {
  size_t n = 0;
  while (hex[0] && hex[1]) {
    if (n >= cap) return (size_t)0 - 1;
    unsigned v = 0;
    for (int k = 0; k < 2; ++k) {
      char c = hex[k];
      unsigned nib = (c >= '0' && c <= '9') ? (unsigned)(c - '0')
                   : (c >= 'a' && c <= 'f') ? (unsigned)(c - 'a' + 10)
                                            : (unsigned)(c - 'A' + 10);
      v = (v << 4) | nib;
    }
    out[n++] = (uint8_t)v;
    hex += 2;
  }
  return n;
}

// ---------------------------------------------------------------- tests

static void testV1encodeDefaults() {
  beginTest("V1_encodeDefaults");
  uint8_t out[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), out);
  // SPEC-PADS PV1 supersedes VV1 and W1 as the encoding of the defaults
  CHECK(hexEq(out, sizeof(out), "0400FF193C140F0F0A14141414141403080A02FF003A1FFFC81FE0FF2E88FF9A2E00002001FF030C020B050004000600"),
        "encode(defaults) != PV1");
}

static void testDefaultsFields() {
  beginTest("defaults");
  badge::Settings d = badge::defaults();
  CHECK(d.mode == 0, "mode default 0");
  CHECK(d.brightness == 255, "brightness default 255");
  CHECK(d.fallPxPerS == 25, "fallPxPerS default 25");
  CHECK(d.peakHold10ms == 60, "peakHold10ms default 60");
  CHECK(d.cometPxPerS == 20, "cometPxPerS default 20");
  CHECK(d.beatRatioX10 == 15, "beatRatioX10 default 15");
  CHECK(d.classicColor100ms == 15, "classicColor100ms default 15");
  CHECK(d.volStep == 10, "volStep default 10");
  for (int i = 0; i < badge::NUM_PADS; ++i) {
    CHECK(d.touchThreshold[i] == 20, "touchThreshold default 20");
  }
  CHECK(d.touchHysteresis == 3, "touchHysteresis default 3");
  CHECK(d.idleAnim == 8 && d.idleSpeedX10 == 10 && d.idleCycleMin == 2 && d.idleBrightness == 255,
        "idle defaults 8/10/2/255 (SPEC-IDLE Q1)");
  CHECK(badge::equal(d, badge::defaults()), "equal(defaults, defaults)");
}

static void testV2decodeClamp() {
  beginTest("V2_decodeClamp");
  uint8_t in[16];
  size_t n = parseHex("010700FFFFFFFFFFFF00FF05787904FF", in, sizeof(in));
  CHECK(n == 16, "V2 input length");
  badge::Settings s;
  badge::DecodeResult r = badge::decodeSettings(in, n, &s);
  CHECK(r == badge::DECODE_OK, "V2 decode OK");
  uint8_t out[badge::SETTINGS_LEN];
  badge::encodeSettings(s, out);
  CHECK(hexEq(out, sizeof(out), "04000864C83C28642005780578780514080A02FF003A1FFFC81FE0FF2E88FF9A2E00002001FF030C020B050004000600"),
        "encode(decode(V2)) != expected (v4, idle, v3 and v4 defaults)");
}

static void testV3LengthAndVersion() {
  beginTest("V3_errors");
  uint8_t buf[badge::SETTINGS_LEN + 1];
  size_t n = parseHex("0100FF193C140F0F0A141414141414", buf, sizeof(buf));
  CHECK(n == 15, "shorter vector is 15 bytes");
  badge::Settings s = badge::defaults();
  CHECK(badge::decodeSettings(buf, 15, &s) == badge::DECODE_BAD_LENGTH, "15 bytes -> BAD_LENGTH");
  CHECK(badge::equal(s, badge::defaults()), "out unchanged on BAD_LENGTH");

  badge::encodeSettings(badge::defaults(), buf);
  buf[badge::SETTINGS_LEN] = 0x00;
  CHECK(badge::decodeSettings(buf, 17, &s) == badge::DECODE_BAD_LENGTH, "17 bytes -> BAD_LENGTH");
  CHECK(badge::decodeSettings(buf, 21, &s) == badge::DECODE_BAD_LENGTH, "21 bytes -> BAD_LENGTH");

  badge::encodeSettings(badge::defaults(), buf);
  buf[0] = 0x02;
  CHECK(badge::decodeSettings(buf, 16, &s) == badge::DECODE_BAD_VERSION, "16 bytes with version 2 -> BAD_VERSION");
  buf[0] = 0x01;
  CHECK(badge::decodeSettings(buf, 20, &s) == badge::DECODE_BAD_VERSION, "20 bytes with version 1 -> BAD_VERSION");
  CHECK(badge::equal(s, badge::defaults()), "out unchanged on BAD_VERSION");

  CHECK(badge::decodeSettings(buf, 0, &s) == badge::DECODE_BAD_LENGTH, "0 bytes -> BAD_LENGTH");
}

static void testV4encodePads() {
  beginTest("V4_encodePads");
  uint16_t raw[badge::NUM_PADS] = { 61, 75, 57, 1000, 65535, 0 };
  uint8_t out[badge::PADS_LEN];
  badge::encodePads(raw, 0x21, out);
  CHECK(hexEq(out, sizeof(out), "3D004B003900E803FFFF000021"), "encodePads != V4");
}

static void testV5encodeStatus() {
  beginTest("V5_encodeStatus");
  badge::Status st;
  st.mode = 2;
  st.connected = true;
  st.playing = false;
  st.muted = true;
  st.volume = 127;
  st.pairingSecondsLeft = 60;
  st.idleAnim = 5;
  uint8_t out[badge::STATUS_LEN];
  badge::encodeStatus(st, out);
  CHECK(hexEq(out, sizeof(out), "02020100017F3C070805"), "encodeStatus != X1 (SPEC.md, replaces W5)");
}

static void testV6roundTrip() {
  beginTest("V6_roundTrip");
  badge::Settings s;
  CHECK(badge::decodeSettings((const uint8_t *)"", 0, &s) == badge::DECODE_BAD_LENGTH,
        "empty -> BAD_LENGTH");
  uint8_t v1[16];
  size_t vn = parseHex("0100FF193C140F0F0A14141414141403", v1, sizeof(v1));
  CHECK(vn == 16, "V1 vector is 16 bytes");
  CHECK(badge::decodeSettings(v1, 16, &s) == badge::DECODE_OK, "decode(V1) OK");
  CHECK(badge::equal(s, badge::defaults()), "decode(V1) == defaults");

  badge::Settings t = badge::defaults();
  t.mode = 3;
  t.brightness = 200;
  t.fallPxPerS = 7;
  t.peakHold10ms = 199;
  t.cometPxPerS = 5;
  t.beatRatioX10 = 11;
  t.classicColor100ms = 100;
  t.volStep = 32;
  for (int i = 0; i < badge::NUM_PADS; ++i) t.touchThreshold[i] = (uint8_t)(5 + i * 20);
  t.touchHysteresis = 20;
  t.idleAnim = 5;
  t.idleSpeedX10 = 33;
  t.idleCycleMin = 60;
  t.idleBrightness = 8;
  uint8_t enc[badge::SETTINGS_LEN], dec[badge::SETTINGS_LEN];
  badge::encodeSettings(t, enc);
  badge::Settings back;
  CHECK(badge::decodeSettings(enc, badge::SETTINGS_LEN, &back) == badge::DECODE_OK, "decode(encode(t)) OK");
  badge::encodeSettings(back, dec);
  CHECK(memcmp(enc, dec, badge::SETTINGS_LEN) == 0, "decode(encode(t)) == t");
  CHECK(badge::equal(t, back), "round trip equal");
}

static void testS4toRendererConfig() {
  beginTest("S4_toRendererConfig");
  ledfx::Config c = badge::toRendererConfig(badge::defaults());
  ledfx::Config d = ledfx::defaultConfig();
  CHECK(c.brightness == d.brightness, "brightness");
  CHECK(c.fallPxPerS == d.fallPxPerS, "fallPxPerS");
  CHECK(c.peakHoldMs == d.peakHoldMs, "peakHoldMs");
  CHECK(c.cometPxPerS == d.cometPxPerS, "cometPxPerS");
  CHECK(c.beatRatioX10 == d.beatRatioX10, "beatRatioX10");
  CHECK(c.classicColorMs == d.classicColorMs, "classicColorMs");

  badge::Settings s = badge::defaults();
  s.peakHold10ms = 7;
  s.classicColor100ms = 33;
  ledfx::Config c2 = badge::toRendererConfig(s);
  CHECK(c2.peakHoldMs == 70, "peakHoldMs = peakHold10ms * 10");
  CHECK(c2.classicColorMs == 3300, "classicColorMs = classicColor100ms * 100");
}

static void testClampLimits() {
  beginTest("clamp_limits");
  // all-zero payload: every field clamps up to its minimum, mode stays 0.
  uint8_t lo[badge::SETTINGS_LEN];
  memset(lo, 0, sizeof(lo));
  lo[0] = badge::PROTO_VERSION;
  badge::Settings s;
  CHECK(badge::decodeSettings(lo, sizeof(lo), &s) == badge::DECODE_OK, "decode all-zero OK");
  CHECK(s.mode == 0, "mode 0 stays 0");
  CHECK(s.brightness == 8, "brightness min 8");
  CHECK(s.fallPxPerS == 5, "fallPxPerS min 5");
  CHECK(s.peakHold10ms == 0, "peakHold10ms min 0");
  CHECK(s.cometPxPerS == 5, "cometPxPerS min 5");
  CHECK(s.beatRatioX10 == 11, "beatRatioX10 min 11");
  CHECK(s.classicColor100ms == 3, "classicColor100ms min 3");
  CHECK(s.volStep == 1, "volStep min 1");
  for (int i = 0; i < badge::NUM_PADS; ++i) CHECK(s.touchThreshold[i] == 5, "threshold min 5");
  CHECK(s.touchHysteresis == 1, "hysteresis min 1");
  CHECK(s.idleAnim == 0 && s.idleSpeedX10 == 2 && s.idleCycleMin == 1 && s.idleBrightness == 8, "idle minima");

  // all-0xFF payload: clamps down to the maxima; mode > 6 becomes 0.
  uint8_t hi[badge::SETTINGS_LEN];
  memset(hi, 0xFF, sizeof(hi));
  hi[0] = badge::PROTO_VERSION;
  CHECK(badge::decodeSettings(hi, sizeof(hi), &s) == badge::DECODE_OK, "decode all-FF OK");
  CHECK(s.mode == 0, "mode > 6 becomes 0");
  CHECK(s.brightness == 255, "brightness max 255");
  CHECK(s.fallPxPerS == 100, "fallPxPerS max 100");
  CHECK(s.peakHold10ms == 200, "peakHold10ms max 200");
  CHECK(s.cometPxPerS == 60, "cometPxPerS max 60");
  CHECK(s.beatRatioX10 == 40, "beatRatioX10 max 40");
  CHECK(s.classicColor100ms == 100, "classicColor100ms max 100");
  CHECK(s.volStep == 32, "volStep max 32");
  for (int i = 0; i < badge::NUM_PADS; ++i) CHECK(s.touchThreshold[i] == 120, "threshold max 120");
  CHECK(s.touchHysteresis == 20, "hysteresis max 20");
  CHECK(s.idleAnim == 8 && s.idleSpeedX10 == 40 && s.idleCycleMin == 60 && s.idleBrightness == 255, "idle maxima");

  // exact boundaries are kept unchanged (mode 6 is valid).
  badge::Settings b = badge::defaults();
  b.mode = 6;
  uint8_t enc[badge::SETTINGS_LEN], dec[badge::SETTINGS_LEN];
  badge::encodeSettings(b, enc);
  CHECK(enc[1] == 6, "mode 6 encodes as 6");
  badge::Settings back;
  badge::decodeSettings(enc, sizeof(enc), &back);
  badge::encodeSettings(back, dec);
  CHECK(memcmp(enc, dec, badge::SETTINGS_LEN) == 0, "mode 6 round trip (X2)");
}

static void testB1encodeClamps() {
  beginTest("B1_encodeClamps");
  badge::Settings s = badge::defaults();
  s.mode = 7;
  s.brightness = 0;
  s.fallPxPerS = 200;
  s.peakHold10ms = 255;
  s.cometPxPerS = 0;
  s.beatRatioX10 = 5;
  s.classicColor100ms = 255;
  s.volStep = 0;
  for (int i = 0; i < badge::NUM_PADS; ++i) s.touchThreshold[i] = (uint8_t)(i * 40);
  s.touchHysteresis = 0;
  uint8_t out[badge::SETTINGS_LEN];
  badge::encodeSettings(s, out);
  CHECK(out[0] == badge::PROTO_VERSION, "B1: byte 0 always PROTO_VERSION");
  CHECK(out[1] == 0, "mode 7 -> 0");
  CHECK(out[2] == 8, "brightness 0 -> 8");
  CHECK(out[3] == 100, "fallPxPerS 200 -> 100");
  CHECK(out[4] == 200, "peakHold10ms 255 -> 200");
  CHECK(out[5] == 5, "cometPxPerS 0 -> 5");
  CHECK(out[6] == 11, "beatRatioX10 5 -> 11");
  CHECK(out[7] == 100, "classicColor100ms 255 -> 100");
  CHECK(out[8] == 1, "volStep 0 -> 1");
  CHECK(out[9] == 5, "threshold 0 -> 5");
  CHECK(out[10] == 40, "threshold 40 kept");
  CHECK(out[11] == 80, "threshold 80 kept");
  CHECK(out[12] == 120, "threshold 120 kept");
  CHECK(out[13] == 120, "threshold 160 -> 120");
  CHECK(out[14] == 120, "threshold 200 -> 120");
  CHECK(out[15] == 1, "hysteresis 0 -> 1");

  // encode of an out-of-range struct matches decode of the clamped bytes.
  badge::Settings back;
  CHECK(badge::decodeSettings(out, sizeof(out), &back) == badge::DECODE_OK, "decode clamped OK");
  uint8_t out2[badge::SETTINGS_LEN];
  badge::encodeSettings(back, out2);
  CHECK(memcmp(out, out2, sizeof(out)) == 0, "encode(decode(encode(s))) == encode(s)");
}

static void testB2nullPointers() {
  beginTest("B2_nullPointers");
  badge::Settings s = badge::defaults();
  CHECK(badge::decodeSettings(NULL, 0, &s) == badge::DECODE_BAD_LENGTH, "NULL, len 0 -> BAD_LENGTH");
  CHECK(badge::decodeSettings(NULL, 16, &s) == badge::DECODE_BAD_LENGTH, "NULL, len 16 -> BAD_LENGTH");
  CHECK(badge::equal(s, badge::defaults()), "out untouched");

  uint8_t good[badge::SETTINGS_LEN];
  badge::encodeSettings(badge::defaults(), good);
  CHECK(badge::decodeSettings(good, badge::SETTINGS_LEN, NULL) == badge::DECODE_OK, "out NULL valid -> OK");
  good[0] = 0x05;
  CHECK(badge::decodeSettings(good, badge::SETTINGS_LEN, NULL) == badge::DECODE_BAD_VERSION,
        "out NULL bad version -> BAD_VERSION");
  CHECK(badge::decodeSettings(good, 15, NULL) == badge::DECODE_BAD_LENGTH,
        "out NULL bad length -> BAD_LENGTH");
}

static void testB3padsMask() {
  beginTest("B3_padsMask");
  uint16_t raw[badge::NUM_PADS] = { 0, 1, 2, 3, 4, 5 };
  uint8_t out[badge::PADS_LEN];
  badge::encodePads(raw, 0xFF, out);
  CHECK(out[12] == 0x3F, "mask 0xFF is masked to 0x3F");
  badge::encodePads(raw, 0x21, out);
  CHECK(out[12] == 0x21, "mask 0x21 kept");
  badge::encodePads(raw, 0x00, out);
  CHECK(out[12] == 0x00, "mask 0 kept");
  CHECK(out[0] == 0 && out[1] == 0 && out[2] == 1 && out[3] == 0, "little-endian raw values");
}

static void testS3statusEdges() {
  beginTest("S3_statusEdges");
  badge::Status st;
  st.mode = 9;
  st.connected = false;
  st.playing = true;
  st.muted = false;
  st.volume = 200;
  st.pairingSecondsLeft = 200;
  st.idleAnim = 9;
  uint8_t out[badge::STATUS_LEN];
  badge::encodeStatus(st, out);
  CHECK(out[0] == 2, "version");
  CHECK(out[8] == 8, "idle animation count");
  CHECK(out[9] == 0, "idle animation 9 -> 0");
  CHECK(out[1] == 0, "mode 9 -> 0");
  CHECK(out[2] == 0, "connected false -> 0");
  CHECK(out[3] == 1, "playing true -> 1");
  CHECK(out[4] == 0, "muted false -> 0");
  CHECK(out[5] == 127, "volume 200 -> 127");
  CHECK(out[6] == 60, "secondsLeft 200 -> 60");
  CHECK(out[7] == 7, "number of modes = 7");

  st.mode = 6;
  st.volume = 0;
  st.pairingSecondsLeft = 0;
  badge::encodeStatus(st, out);
  CHECK(out[1] == 6, "mode 6 kept");
  CHECK(out[5] == 0, "volume 0 kept");
  CHECK(out[6] == 0, "secondsLeft 0 kept");
}

static void testS5pairingGate() {
  beginTest("S5_pairingGate");
  badge::PairingGate g;
  CHECK(!g.isOpen(0), "closed after construction");
  CHECK(!g.isOpen(12345), "closed after construction (any now)");
  CHECK(g.secondsLeft(0) == 0, "secondsLeft 0 when closed");

  const uint32_t t = 1000;
  g.open(t);
  CHECK(g.isOpen(t), "open at t");
  CHECK(g.isOpen(t + 59999), "open at t+59999");
  CHECK(!g.isOpen(t + 60000), "closed at t+60000");
  CHECK(!g.isOpen(t + 1), "stays closed after expiry");

  g.open(t);
  CHECK(g.secondsLeft(t) == 60, "secondsLeft(t) = 60");
  CHECK(g.secondsLeft(t + 1) == 60, "secondsLeft(t+1) = 60");
  CHECK(g.secondsLeft(t + 59000) == 1, "secondsLeft(t+59000) = 1");
  CHECK(g.secondsLeft(t + 59001) == 1, "secondsLeft(t+59001) = 1");
  CHECK(g.secondsLeft(t + 59999) == 1, "secondsLeft(t+59999) = 1");
  CHECK(g.secondsLeft(t + 60000) == 0, "secondsLeft(t+60000) = 0");

  // B4: secondsLeft clears the gate when it observes expiry.
  g.open(t);
  CHECK(g.secondsLeft(t + 60000) == 0, "secondsLeft expiry -> 0");
  CHECK(!g.isOpen(t + 500), "B4: gate cleared by secondsLeft expiry, even for an earlier now");

  // close() closes an open gate.
  g.open(t);
  g.close();
  CHECK(!g.isOpen(t), "close() closes the gate");
  CHECK(g.secondsLeft(t) == 0, "secondsLeft 0 after close()");

  // reopen restarts the window.
  g.open(500);
  g.open(t);
  CHECK(!g.isOpen(t + 60100), "reopen restarts the window");

  // wrap: open just before 2^32, still open after the wrap, closed 60000 ms later.
  const uint32_t near = 0xFFFFFFFFu - 999u;
  g.open(near);
  CHECK(g.isOpen(near + 1000), "open across the wrap");
  CHECK(g.secondsLeft(near) == 60, "secondsLeft before wrap = 60");
  CHECK(g.secondsLeft(0u) == 59, "secondsLeft 1000 ms in, after wrap = 59");
  CHECK(g.secondsLeft(1000u) == 58, "secondsLeft 2000 ms in, after wrap = 58");

  // exact wrap boundary: openedAt + PAIR_WINDOW_MS
  const uint32_t opened = 0xFFFFF000u;
  g.open(opened);
  CHECK(!g.isOpen(opened + 60000u), "not open exactly at window end, across wrap");
  g.open(opened);
  CHECK(g.isOpen(opened + 59999u), "open 1 ms before window end, across wrap");
}

int main() {
  testV1encodeDefaults();
  testDefaultsFields();
  testV2decodeClamp();
  testV3LengthAndVersion();
  testV4encodePads();
  testV5encodeStatus();
  testV6roundTrip();
  testS4toRendererConfig();
  testClampLimits();
  testB1encodeClamps();
  testB2nullPointers();
  testB3padsMask();
  testS3statusEdges();
  testS5pairingGate();
  printf("%d passed, %d failed\n", g_checks - g_failures, g_failures);
  return g_failures == 0 ? 0 : 1;
}
