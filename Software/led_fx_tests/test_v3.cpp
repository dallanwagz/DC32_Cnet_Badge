// Host tests for settings v3 (SPEC-V3.md): protocol, palette, beat flash, dim when idle.
#include "badge_player.h"
#include "badge_settings.h"
#include "led_fx.h"
#include <stdio.h>
#include <string.h>

using namespace ledfx;

static int gPass = 0, gFail = 0;
static const char *gTest = "";
#define CHECK(c, msg) \
  do { if (c) ++gPass; else { ++gFail; printf("FAIL %s line %d: %s\n", gTest, __LINE__, msg); } } while (0)

static size_t hex(const char *s, uint8_t *out) {
  size_t n = 0;
  unsigned v;
  int used;
  while (sscanf(s, " %2x%n", &v, &used) == 1) { out[n++] = (uint8_t)v; s += used; }
  return n;
}
static bool eqHex(const uint8_t *d, size_t len, const char *want) {
  uint8_t w[64];
  return hex(want, w) == len && memcmp(d, w, len) == 0;
}
static bool is(Rgb c, int r, int g, int b) { return c.r == r && c.g == g && c.b == b; }
static bool eq(Rgb a, Rgb b) { return is(a, b.r, b.g, b.b); }
static bool same(const Rgb *a, const Rgb *b) { return memcmp(a, b, sizeof(Rgb) * NUM_LEDS) == 0; }
static Rgb scaled(Rgb c, int a, int b) {
  Rgb o = { (uint8_t)(c.r * a / b), (uint8_t)(c.g * a / b), (uint8_t)(c.b * a / b) };
  return o;
}

static const char *V1 = "01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03";
static const char *W1 = "02 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF";
static const char *W3 = "02 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00";
static const char *VV1 = "03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20";
static const char *VV2_IN = "03 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00 05 01 02 03 04 05 06 07 08 09 0A 0B FF 02 F1 FF";
static const char *VV2 = "03 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08 04 01 02 03 04 05 06 07 08 09 0A 0B FF 01 F0 FF";

static badge::DecodeResult dec(const char *s, badge::Settings *out) {
  uint8_t b[64];
  size_t n = hex(s, b);
  return badge::decodeSettings(b, n, out);
}
static bool encodes(const badge::Settings &s, const char *want) {
  uint8_t b[badge::SETTINGS_LEN_V3];  // the v3 form; v4 is tested in test_pads.cpp
  badge::encodeSettingsV3(s, b);
  return eqHex(b, sizeof(b), want);
}

static void testProtocol() {
  using namespace badge;
  gTest = "VV1";
  CHECK(encodes(defaults(), VV1), "encode(defaults)");
  Settings s;
  CHECK(dec(VV1, &s) == DECODE_OK && equal(s, defaults()), "decode(VV1)");
  CHECK(dec(W1, &s) == DECODE_OK && equal(s, defaults()), "decode(W1)");
  CHECK(dec(V1, &s) == DECODE_OK && equal(s, defaults()), "decode(V1)");
  gTest = "VV2";
  Settings v2;
  CHECK(dec(VV2_IN, &v2) == DECODE_OK && encodes(v2, VV2), "clamps");
  gTest = "VV3";
  uint8_t b[64] = {};
  const size_t bad[] = { 0, 15, 17, 19, 21, 35, 37 };
  for (size_t i = 0; i < 7; ++i) for (int v = 0; v < 5; ++v) {
    b[0] = (uint8_t)v;
    s = v2;
    CHECK(decodeSettings(b, bad[i], &s) == DECODE_BAD_LENGTH && equal(s, v2), "length");
  }
  for (int v = 0; v < 6; ++v) {
    b[0] = (uint8_t)v;
    CHECK((decodeSettings(b, 36, NULL) == DECODE_OK) == (v == 3), "36 bytes are v3");
    CHECK((decodeSettings(b, 20, NULL) == DECODE_OK) == (v == 2), "20 bytes are v2");
    CHECK((decodeSettings(b, 16, NULL) == DECODE_OK) == (v == 1), "16 bytes are v1");
  }
  gTest = "VV4 merge";
  size_t n = hex(W3, b);
  CHECK(mergeSettings(b, n, v2, &s) == DECODE_OK && encodes(s, VV2), "W3 on VV2");
  n = hex(W1, b);
  CHECK(mergeSettings(b, n, v2, &s) == DECODE_OK && encodes(s,
    "03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 04 01 02 03 04 05 06 07 08 09 0A 0B FF 01 F0 FF"),
    "a v2 write keeps the v3 fields");
  n = hex(V1, b);
  CHECK(mergeSettings(b, n, v2, &s) == DECODE_OK && encodes(s,
    "03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 02 01 08 04 01 02 03 04 05 06 07 08 09 0A 0B FF 01 F0 FF"),
    "a v1 write keeps the idle fields too");
  gTest = "VV5";
  uint8_t old[SETTINGS_LEN_V2];
  encodeSettingsV2(v2, old);
  CHECK(eqHex(old, sizeof(old), "02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08"), "v2 form");
  gTest = "VV6";
  uint8_t p[player::STATE_LEN];
  player::State st = { 0xFF, player::SLEEP_OFF, 0, 0, false, false, 0 };  // this firmware's own value: SPEC-PAIR KV7
  player::encodeState(st, p);
  CHECK(eqHex(p, sizeof(p), "01 FF 00 00 00 00 00 00 00 00 00"), "capability bits");
  gTest = "VV8";
  st.lightsOff = true;
  player::encodeState(st, p);
  CHECK(eqHex(p, sizeof(p), "01 FF 00 00 00 00 00 00 00 01 00"), "lights resting");

  gTest = "VA11";
  for (int k = 0; k < 4; ++k) {
    AuthActions a = authActions((k & 1) != 0, (k & 2) != 0);
    CHECK(a.encrypted == ((k & 1) != 0) && a.wakeLights == ((k & 1) != 0), "an encrypted link wakes, a failed one does not");
    CHECK(a.bonded == (k == 3), "bonded only while pairing is open");
  }

  gTest = "B32 stored";
  uint8_t v3[SETTINGS_LEN_V3];
  encodeSettingsV3(v2, v3);
  Settings got = defaults();
  CHECK(loadStored(old, 20, v3, 36, NULL, 0, &got) && equal(got, v2), "both keys");
  // Rolled back, changed there, updated again: common fields from the old firmware, v3 fields still there
  n = hex(W1, b);
  CHECK(loadStored(b, n, v3, 36, NULL, 0, &got) && got.brightness == 255 && got.paletteStops == 4 && got.dimAfterMin == 240,
        "after a rollback");
  CHECK(loadStored(b, n, NULL, 0, NULL, 0, &got) && equal(got, defaults()), "first start after the update");
  CHECK(loadStored(NULL, 0, v3, 36, NULL, 0, &got) && equal(got, v2), "only the new key");
  got = v2;
  CHECK(!loadStored(NULL, 0, NULL, 0, NULL, 0, &got) && equal(got, v2), "neither key");
  v3[0] = 9;
  CHECK(loadStored(old, 20, v3, 36, NULL, 0, &got) && got.paletteStops == 0 && got.brightness == 8, "unknown v3 is ignored");

  gTest = "H1 mapping";
  Config c = toRendererConfig(v2);
  CHECK(c.paletteStops == 4 && is(c.palette[0], 1, 2, 3) && is(c.palette[3], 10, 11, 255), "palette");
  CHECK(c.beatFlash == 1 && c.dimAfterMin == 240 && c.dimLevel == 255, "the rest");
  Config a = toRendererConfig(defaults()), d = defaultConfig();
  CHECK(a.paletteStops == d.paletteStops && memcmp(a.palette, d.palette, sizeof(d.palette)) == 0 &&
        a.beatFlash == d.beatFlash && a.dimAfterMin == d.dimAfterMin && a.dimLevel == d.dimLevel, "defaults agree");
}

static const Rgb RBW[4] = { { 255, 0, 0 }, { 0, 0, 255 }, { 255, 255, 255 }, { 9, 9, 9 } };

static void testLookups() {
  gTest = "VV7";
  CHECK(is(paletteLine(RBW, 3, 0), 255, 0, 0), "line 0");
  CHECK(is(paletteLine(RBW, 3, 64), 127, 0, 128), "line 64");
  CHECK(is(paletteLine(RBW, 3, 128), 0, 0, 253), "line 128");
  CHECK(is(paletteLine(RBW, 3, 255), 85, 85, 85), "line 255");
  CHECK(is(paletteLoop(RBW, 3, 0), 255, 0, 0), "loop 0");
  CHECK(is(paletteLoop(RBW, 3, 64), 63, 0, 191), "loop 64");
  CHECK(is(paletteLoop(RBW, 3, 128), 63, 63, 127), "loop 128");
  CHECK(is(paletteLoop(RBW, 3, 255), 251, 1, 1), "loop 255");
  const Rgb one = { 10, 20, 30 };
  bool all = true, cap = true;
  for (int p = 0; p < 256; ++p) {
    if (!eq(paletteLine(&one, 1, (uint8_t)p), one) || !eq(paletteLoop(&one, 1, (uint8_t)p), one)) all = false;
    for (int n = 1; n <= 4; ++n) {
      Rgb a = paletteLine(RBW, n, (uint8_t)p), b = paletteLoop(RBW, n, (uint8_t)p);
      if (a.r + a.g + a.b > 255 || b.r + b.g + b.b > 255) cap = false;
    }
  }
  CHECK(all, "one stop");
  CHECK(cap, "R1 at every position and stop count");
}

static Inputs at(uint32_t t, bool playing) {
  Inputs in;
  in.nowMs = t;
  in.peak = 0;
  in.bassPeak = 0;
  in.connected = true;
  in.playing = playing;
  in.muted = false;
  in.volume = 64;
  return in;
}
static Config withPalette(int stops) {
  Config c = defaultConfig();
  c.paletteStops = (uint8_t)stops;
  memcpy(c.palette, RBW, sizeof(c.palette));
  return c;
}

// Two renderers with the same input, one with a palette: the pictures' shapes are the same, the colours are H4's.
static void testModes() {
  Rgb o[NUM_LEDS], p[NUM_LEDS];
  gTest = "H4 GRADIENT";
  Renderer g(1);
  g.setConfig(withPalette(3));
  Inputs in = at(0, true);
  in.peak = 32767;
  g.render(in, o);
  for (int i = 0; i < NUM_LEDS; ++i) CHECK(eq(o[i], paletteLine(RBW, 3, (uint8_t)(i * 255 / 7))), "along the meter");
  in = at(200, true);  // 5 pixels down; the peak dot stays white
  g.render(in, o);
  CHECK(is(o[7], 85, 85, 85) && is(o[4], 0, 0, 0) && eq(o[0], RBW[0]), "peak dot is a highlight (H5)");

  gTest = "H4 one colour a frame";
  for (int m = MODE_CLASSIC; m <= MODE_PULSE; m += MODE_PULSE - MODE_CLASSIC) {
    Renderer r(7);
    r.setMode(m);
    Config c = withPalette(1);
    r.setConfig(c);
    in = at(0, true);
    in.peak = 32767;
    in.bassPeak = 20000;
    r.render(in, o);
    for (int i = 0; i < NUM_LEDS; ++i) CHECK(is(o[i], 255, 0, 0), "a one-colour palette fills the meter with it");
  }

  gTest = "H4 SPECTRUM";
  Renderer s(1);
  s.setMode(MODE_SPECTRUM);
  s.setConfig(withPalette(3));
  in = at(0, true);
  for (int i = 0; i < NUM_LEDS; ++i) in.bands[i] = 128;  // f = 128, g = 64, no white
  s.render(in, o);
  for (int i = 0; i < NUM_LEDS; ++i)
    CHECK(eq(o[i], scaled(paletteLine(RBW, 3, (uint8_t)(i * 255 / 7)), 64, 256)), "band colours along the palette");

  gTest = "H4 RAINBOW and idle RAINBOW";
  Renderer r(1);
  r.setMode(MODE_RAINBOW);
  r.setConfig(withPalette(3));
  in = at(0, true);
  in.peak = 32767;
  r.render(in, o);
  for (int i = 0; i < NUM_LEDS; ++i) CHECK(eq(o[i], scaled(paletteLoop(RBW, 3, (uint8_t)(i * 32)), 255, 256)), "loop");
  Config c = withPalette(3);
  c.idleAnim = IDLE_RAINBOW;
  Renderer ir(1);
  ir.setConfig(c);
  ir.render(at(0, false), o);
  for (int i = 0; i < NUM_LEDS; ++i) CHECK(eq(o[i], paletteLoop(RBW, 3, (uint8_t)(i * 32))), "idle loop");

  gTest = "H4 WIPE";
  c.idleAnim = IDLE_WIPE;
  Renderer w(1);
  w.setConfig(c);
  w.render(at(0, false), o);
  CHECK(is(o[0], 255, 0, 0) && is(o[1], 0, 0, 0), "starts with stop 0 over black");
  w.render(at(1000, false), o);
  w.render(at(1200, false), o);
  CHECK(is(o[0], 0, 0, 255) && is(o[1], 255, 0, 0), "then stop 1 over stop 0");
  w.render(at(2200, false), o);
  w.render(at(2400, false), o);
  CHECK(is(o[0], 85, 85, 85) && is(o[1], 0, 0, 255), "then stop 2, limited");
  c.paletteStops = 1;
  w.setConfig(c);
  CHECK((w.render(at(2400, false), o), is(o[0], 255, 0, 0) && is(o[1], 0, 0, 0)), "one colour alternates with black");

  gTest = "H4 FIRE";
  c = withPalette(3);
  c.idleAnim = IDLE_FIRE;
  Renderer f(5), plain(5);
  f.setConfig(c);
  c.paletteStops = 0;
  plain.setConfig(c);
  for (uint32_t t = 0; t < 3000; t += 60) {
    f.render(at(t, false), o);
    plain.render(at(t, false), p);
    int h = p[3].r;   // the built-in red channel is the heat, unless the limit scaled it
    if (p[3].r + p[3].g < 250) CHECK(eq(o[3], scaled(paletteLine(RBW, 3, (uint8_t)((h - 64) * 255 / 191)), h, 255)), "heat");
  }

  gTest = "H6";
  Renderer q(9);
  q.setMode(MODE_COMET);
  in = at(0, true);
  in.bassPeak = 20000;
  q.render(in, o);
  Rgb wheelColor = o[0];
  c = withPalette(1);
  q.setConfig(c);
  q.render(at(0, true), o);
  CHECK(is(o[0], 255, 0, 0) && !eq(wheelColor, o[0]), "a palette change recolours a comet that is flying");
  c.paletteStops = 0;
  q.setConfig(c);
  q.render(at(0, true), o);
  CHECK(eq(o[0], wheelColor), "and back");

  gTest = "H1 too many stops";
  c = withPalette(255);
  Config four = withPalette(4);
  Renderer x(3), y(3);
  x.setConfig(c);
  y.setConfig(four);
  CHECK(x.config().paletteStops == 255, "stored as given");
  in = at(0, true);
  in.peak = 32767;
  x.render(in, o);
  y.render(in, p);
  CHECK(same(o, p), "counts as 4");
}

static void testStatusPictures() {
  gTest = "H7";
  for (int scene = 0; scene < 7; ++scene) {
    Renderer a(1), b(1);
    Config c = withPalette(3);
    c.beatFlash = 1;
    b.setConfig(c);
    Rgb o[NUM_LEDS], p[NUM_LEDS];
    Renderer *rs[2] = { &a, &b };
    Rgb *outs[2] = { o, p };
    for (int k = 0; k < 2; ++k) {
      Renderer &r = *rs[k];
      Inputs in = at(0, true);
      r.render(in, outs[k]);
      in = at(100, true);
      in.peak = in.bassPeak = 20000;
      if (scene == 0) r.notify(EVENT_BONDED, 100);
      if (scene == 1) r.setPairing(true);
      if (scene == 2) in.connected = false;
      if (scene == 3) r.notify(EVENT_VOLUME, 100);
      if (scene == 4) r.notify(EVENT_MODE, 100);
      if (scene == 5) in.muted = true;
      if (scene == 6) { r.notify(EVENT_MUTE, 100); in.muted = true; }
      r.render(in, outs[k]);
    }
    CHECK(same(o, p), "a status picture has no palette and no flash");
  }
}

static void testFlash() {
  gTest = "H9 H10";
  for (int m = 0; m < MODE_COUNT; ++m) {
    Renderer a(1), b(1);
    a.setMode(m);
    b.setMode(m);
    Config c = defaultConfig();
    c.beatFlash = 1;
    b.setConfig(c);
    Rgb o[NUM_LEDS], p[NUM_LEDS];
    a.render(at(0, true), o);
    b.render(at(0, true), p);
    CHECK(same(o, p), "no beat, no flash");
    for (uint32_t t = 20; t <= 200; t += 20) {
      Inputs in = at(t, true);
      in.peak = 3000;
      if (t == 20) in.bassPeak = 20000;
      for (int i = 0; i < NUM_LEDS; ++i) in.bands[i] = 90;
      a.render(in, o);
      b.render(in, p);
      int left = t - 20 < 150 ? 150 - (int)(t - 20) : 0;
      for (int i = 0; i < NUM_LEDS; ++i) {
        bool flashes = m != MODE_COMET && m != MODE_PULSE && (i == 7 || (i == 0 && m == MODE_MIRROR));
        Rgb want = o[i];
        if (flashes) {
          want.r = (uint8_t)((o[i].r * (150 - left) + 85 * left) / 150);
          want.g = (uint8_t)((o[i].g * (150 - left) + 85 * left) / 150);
          want.b = (uint8_t)((o[i].b * (150 - left) + 85 * left) / 150);
        }
        CHECK(eq(p[i], want), "flash");
      }
    }
  }
  gTest = "H9 one long frame ends it";
  Renderer r(1);
  Config c = defaultConfig();
  c.beatFlash = 1;
  r.setConfig(c);
  Rgb o[NUM_LEDS];
  Inputs in = at(0, true);
  in.bassPeak = 20000;
  r.render(in, o);
  CHECK(is(o[7], 85, 85, 85), "white on the beat");
  r.render(at(900, true), o);
  CHECK(is(o[7], 0, 0, 0), "gone");
}

// Runs r at 50 fps from *t for ms, and returns the brightest channel sum of the last frame.
static int run(Renderer &r, uint32_t *t, uint32_t ms, bool playing, Rgb out[NUM_LEDS]) {
  for (uint32_t end = *t + ms; *t != end;) {
    *t += 20;
    r.render(at(*t, playing), out);
  }
  int top = 0;
  for (int i = 0; i < NUM_LEDS; ++i) if (out[i].r + out[i].g + out[i].b > top) top = out[i].r + out[i].g + out[i].b;
  return top;
}

static void testDim() {
  gTest = "Z1..Z3";
  Rgb o[NUM_LEDS], p[NUM_LEDS];
  const uint32_t starts[] = { 0, 0xFFFFFF00u - 30000u };   // the second one wraps while waiting
  for (int k = 0; k < 2; ++k) {
    uint32_t t = starts[k], u = starts[k];
    Renderer r(1), ref(1);
    Config c = defaultConfig();
    c.idleAnim = IDLE_RAINBOW;
    ref.setConfig(c);
    c.dimAfterMin = 1;
    c.dimLevel = 51;
    r.setConfig(c);
    r.render(at(t, false), o);
    ref.render(at(u, false), p);
    run(r, &t, 60000, false, o);
    run(ref, &u, 60000, false, p);
    CHECK(same(o, p), "bright until the minute is over");
    run(r, &t, 1500, false, o);
    run(ref, &u, 1500, false, p);
    bool ok = true;
    for (int i = 0; i < NUM_LEDS; ++i) if (!eq(o[i], scaled(p[i], 255 - 204 / 2, 255))) ok = false;
    CHECK(ok, "half way through the fade");
    run(r, &t, 1500, false, o);
    run(ref, &u, 1500, false, p);
    run(r, &t, 7000, false, o);
    run(ref, &u, 7000, false, p);
    ok = true;
    for (int i = 0; i < NUM_LEDS; ++i) if (!eq(o[i], scaled(p[i], 51, 255))) ok = false;
    CHECK(ok, "stays at the level, the animation goes on underneath (Z7)");

    gTest = "Z4";
    r.notify(EVENT_VOLUME, t);
    ref.notify(EVENT_VOLUME, u);
    run(r, &t, 100, false, o);
    run(ref, &u, 100, false, p);
    CHECK(same(o, p), "an overlay is not dimmed");
    run(r, &t, 1200, false, o);
    run(ref, &u, 1200, false, p);
    CHECK(eq(o[0], scaled(p[0], 51, 255)), "and does not end the dimming");

    gTest = "Z5";
    r.wake();
    run(r, &t, 20, false, o);
    run(ref, &u, 20, false, p);
    CHECK(same(o, p), "wake is immediate");
    run(r, &t, 59900, false, o);
    run(ref, &u, 59900, false, p);
    CHECK(same(o, p), "and a full quiet time starts");
    run(r, &t, 5000, false, o);
    run(ref, &u, 5000, false, p);
    CHECK(!same(o, p), "dimmed again");
    run(r, &t, 40, true, o);
    run(ref, &u, 40, true, p);
    run(r, &t, 2000, false, o);
    run(ref, &u, 2000, false, p);
    CHECK(same(o, p), "playback restores it");
    gTest = "Z1..Z3";
  }
  gTest = "Z2 off and never";
  uint32_t t = 0;
  Renderer r(1);
  Config c = defaultConfig();
  c.idleAnim = IDLE_RAINBOW;
  c.dimAfterMin = 1;
  c.dimLevel = 0;
  r.setConfig(c);
  r.render(at(0, false), o);
  CHECK(run(r, &t, 62900, false, o) > 0 && !r.dimmedOff(), "not off before the fade ends (VA12)");
  CHECK(run(r, &t, 120, false, o) == 0 && r.dimmedOff(), "level 0 is dark");
  r.wake();
  CHECK(!r.dimmedOff(), "VA11, VA12: a wake says so at once");
  CHECK(run(r, &t, 20, false, o) > 200, "and lights up");
  CHECK(run(r, &t, 63020, false, o) == 0 && r.dimmedOff(), "dark again");
  r.render(at(t += 20, true), o);
  CHECK(!r.dimmedOff(), "not while music plays");
  run(r, &t, 63020, false, o);
  c.dimLevel = 1;
  r.setConfig(c);
  CHECK(!r.dimmedOff(), "dimmed is not off");
  c.dimLevel = 0;
  c.dimAfterMin = 0;
  r.setConfig(c);
  CHECK(run(r, &t, 20, false, o) > 200, "0 minutes is never");
  t = 0;
  Renderer q(1);
  c.dimAfterMin = 1;
  q.setConfig(c);
  q.render(at(0, true), o);
  Inputs in;
  for (t = 20; t < 70000; t += 20) { in = at(t, true); in.peak = 32767; q.render(in, o); }
  CHECK(o[0].g == 255, "music never dims");
}

// R1, R3 and R4 for every mode, animation and stop count, with everything on.
static void testInvariants() {
  gTest = "R1 R3 R4";
  uint32_t rng = 99;
#define NEXT() (rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5, rng)
  bool cap = true, det = true, wrap = true;
  for (int run = 0; run < 24; ++run) {
    Renderer a(5), b(5), w(5);
    uint32_t t = 0;
    const uint32_t shift = 0xFFFF0000u;
    for (int s = 0; s < 6000; ++s) {
      uint32_t x = NEXT();
      t += x % 60;
      if (s % 250 == 0) {
        Config c = defaultConfig();
        c.paletteStops = (uint8_t)(NEXT() % 6);
        for (int i = 0; i < 4; ++i) {
          Rgb q = { (uint8_t)NEXT(), (uint8_t)NEXT(), (uint8_t)NEXT() };
          if (NEXT() % 3 == 0) q.r = q.g = q.b = 255;
          c.palette[i] = q;
        }
        c.beatFlash = (uint8_t)(NEXT() % 2);
        c.dimAfterMin = (uint8_t)(NEXT() % 2);
        c.dimLevel = (uint8_t)NEXT();
        c.idleAnim = (uint8_t)(NEXT() % 9);
        int m = (int)(NEXT() % MODE_COUNT);
        a.setConfig(c); b.setConfig(c); w.setConfig(c);
        a.setMode(m); b.setMode(m); w.setMode(m);
      }
      if (s % 1700 == 0) { a.wake(); b.wake(); w.wake(); }
      Inputs in = at(t, s % 3000 > 2400);
      in.peak = (uint16_t)(NEXT() & 0x7FFF);
      in.bassPeak = NEXT() % 5 == 0 ? 32767 : 0;
      for (int i = 0; i < NUM_LEDS; ++i) in.bands[i] = (uint8_t)NEXT();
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
  CHECK(cap, "r + g + b <= 255");
  CHECK(det, "deterministic");
  CHECK(wrap, "the same across the wrap");
}

int main() {
  testProtocol();
  testLookups();
  testModes();
  testStatusPictures();
  testFlash();
  testDim();
  testInvariants();
  printf("%d passed, %d failed\n", gPass, gFail);
  return gFail ? 1 : 0;
}
