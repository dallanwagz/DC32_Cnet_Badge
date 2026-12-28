// Host tests for the touch pad map (SPEC-PADS.md): protocol v4, correction, dispatcher.
#include "badge_pair.h"
#include "badge_pads.h"
#include "badge_player.h"
#include "badge_settings.h"
#include "led_fx.h"
#include <stdio.h>
#include <string.h>
#include <vector>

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
static pads::Map mapOf(const char *s) {
  pads::Map m;
  uint8_t b[64];
  hex(s, b);
  for (int i = 0; i < pads::COUNT; ++i) { m.pad[i].tap = b[2 * i]; m.pad[i].hold = b[2 * i + 1]; }
  return m;
}
static bool isMap(const pads::Map &m, const char *s) { return pads::equal(m, mapOf(s)); }

#define V1 "01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03"
#define W1 "02 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF"
#define TAIL " 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20 "
#define VV1 "03" TAIL
#define DEFAULT_MAP "01 FF 03 0C 02 0B 05 00 04 00 06 00"
#define PV1 "04" TAIL DEFAULT_MAP
#define PV3_IN "04 00 63 10 0D 07 05 01 00 00 FF 63"
#define PV3_A "01 FF 03 10 0D 00 05 00 00 00 06 00"
#define PV3_BASE "02 FF 0F 09 10 0F 01 06 07 08 0B 0E"
#define PV3_B "02 FF 0F 10 0D 00 05 00 00 00 0B 0E"

static badge::DecodeResult merge(const char *s, const badge::Settings &base, badge::Settings *out) {
  uint8_t b[64];
  size_t n = hex(s, b);
  return badge::mergeSettings(b, n, base, out);
}

static void testProtocol() {
  using namespace badge;
  uint8_t b[64] = {}, out[SETTINGS_LEN];
  Settings s;
  gTest = "PV1";
  encodeSettings(defaults(), out);
  CHECK(eqHex(out, sizeof(out), PV1), "encode(defaults)");
  const char *same[] = { PV1, VV1, W1, V1 };
  for (int i = 0; i < 4; ++i) CHECK(merge(same[i], defaults(), &s) == DECODE_OK && equal(s, defaults()), "decodes to the defaults");
  uint8_t v3[SETTINGS_LEN_V3];
  encodeSettingsV3(defaults(), v3);
  CHECK(eqHex(v3, sizeof(v3), VV1), "v3 form");

  gTest = "PV2";
  const size_t bad[] = { 0, 35, 37, 47, 49 };
  for (int i = 0; i < 5; ++i) for (int v = 0; v < 6; ++v) {
    b[0] = (uint8_t)v;
    CHECK(decodeSettings(b, bad[i], NULL) == DECODE_BAD_LENGTH, "length");
  }
  for (int v = 0; v < 7; ++v) {
    b[0] = (uint8_t)v;
    CHECK((decodeSettings(b, 48, NULL) == DECODE_OK) == (v == 4), "48 bytes are v4");
    CHECK((decodeSettings(b, 36, NULL) == DECODE_OK) == (v == 3), "36 bytes are v3");
  }

  gTest = "PV4";
  Settings base = defaults();
  base.padMap = mapOf(PV3_BASE);
  for (int i = 1; i < 4; ++i) CHECK(merge(same[i], base, &s) == DECODE_OK && isMap(s.padMap, PV3_BASE), "an older app keeps the map");
  CHECK(merge("04" TAIL PV3_IN, base, &s) == DECODE_OK && isMap(s.padMap, PV3_B), "a v4 write is corrected against the live map");
  CHECK(!equal(s, base), "equal() sees the map");

  gTest = "PV5";
  s = defaults();
  s.padMap = mapOf(PV3_A);
  encodeSettings(s, out);
  CHECK(eqHex(out, sizeof(out), "04" TAIL PV3_A), "encode");
  s.padMap = mapOf(PV3_IN);
  encodeSettings(s, out);
  CHECK(eqHex(out, sizeof(out), "04" TAIL PV3_A), "nothing invalid ever leaves");

  gTest = "PV6";
  uint8_t p[player::STATE_LEN];
  player::State st = { player::CAPABILITIES, player::SLEEP_OFF, 0, 0, false, true, 5 };
  player::encodeState(st, p);
  CHECK(eqHex(p, sizeof(p), "01 FF 07 00 00 00 00 00 00 02 05"), "PLAYER");
  st.lightsOff = true;
  player::encodeState(st, p);
  CHECK(p[9] == 3, "both kinds of dark");
  CHECK((player::CAPABILITIES & ~player::CAP_PAIRING) == 0x4FF, "PS4");

  gTest = "PS3";
  Settings mine = defaults(), got;
  mine.brightness = 100;
  mine.paletteStops = 3;
  mine.padMap = mapOf(PV3_BASE);
  uint8_t s2[SETTINGS_LEN_V2], s3[SETTINGS_LEN_V3], s4[SETTINGS_LEN];
  encodeSettingsV2(mine, s2);
  encodeSettingsV3(mine, s3);
  encodeSettings(mine, s4);
  CHECK(loadStored(s2, 20, s3, 36, s4, 48, &got) && equal(got, mine), "all keys");
  CHECK(loadStored(NULL, 0, NULL, 0, s4, 48, &got) && equal(got, mine), "only the new one");
  s3[20] = 1;
  s2[2] = 50;
  CHECK(loadStored(s2, 20, s3, 36, s4, 48, &got) && got.brightness == 50 && got.paletteStops == 1 && isMap(got.padMap, PV3_BASE),
        "changed after a rollback: each field from the newest key that has it");
  CHECK(loadStored(s2, 20, s3, 36, NULL, 0, &got) && isMap(got.padMap, DEFAULT_MAP) && got.paletteStops == 1, "first start after the update");
  CHECK(!loadStored(NULL, 0, NULL, 0, NULL, 0, &got), "nothing stored");
}

static void testCorrect() {
  using namespace pads;
  gTest = "PV3";
  CHECK(isMap(correct(mapOf(PV3_IN), defaultMap()), PV3_A), "on the defaults");
  CHECK(isMap(correct(mapOf(PV3_IN), mapOf(PV3_BASE)), PV3_B), "on another map");
  CHECK(isMap(correct(mapOf(PV3_BASE), defaultMap()), PV3_BASE), "a valid map is left alone");
  gTest = "PM6 every byte";
  bool rules = true, again = true, kept = true;
  const Map bases[2] = { defaultMap(), mapOf(PV3_BASE) };
  for (int k = 0; k < 2; ++k) for (int pad = 0; pad < COUNT; ++pad) for (int tap = 0; tap < 256; ++tap) for (int hold = 0; hold < 256; ++hold) {
    Map m = bases[k];
    m.pad[pad].tap = (uint8_t)tap;
    m.pad[pad].hold = (uint8_t)hold;
    Map c = correct(m, bases[k]);
    const PadActions p = c.pad[pad];
    if (p.tap >= ACT_COUNT || (pad == PLAY ? p.hold != ACT_PAIR || repeats(p.tap) : p.hold >= ACT_COUNT)) rules = false;
    if (repeats(p.tap) && p.hold != ACT_NONE) rules = false;
    if (!equal(correct(c, bases[1 - k]), c)) again = false;
    for (int o = 0; o < COUNT; ++o) if (o != pad && memcmp(&c.pad[o], &bases[k].pad[o], sizeof(PadActions)) != 0) kept = false;
  }
  CHECK(rules, "always follows PM3..PM5");
  CHECK(again, "correcting twice changes nothing");
  CHECK(kept, "other pads are left alone");
}

// The scanner's part around the dispatcher, without the electrodes: debounced state per 10 ms scan
struct Old {  // what the sketch did before (build 10)
  bool pressed, touching, holdDone;
  uint32_t changedAt, nextRepeatAt, pressedAt;
};
struct New { bool pressed, touching; uint32_t changedAt; };

// Old actions as the codes of today: a press or repeat of a volume pad, mute, a release, a hold
static int oldScan(Old &b, int id, bool touching, uint32_t now) {
  const bool rep = id == pads::VDN || id == pads::VUP;
  if (touching != b.touching) { b.touching = touching; b.changedAt = now; }
  const int onPress = id == pads::VDN ? pads::ACT_VOLUME_DOWN : id == pads::VUP ? pads::ACT_VOLUME_UP : id == pads::MUTE ? pads::ACT_MUTE : 0;
  const int onRelease = id == pads::PLAY ? pads::ACT_PLAY_PAUSE : id == pads::RWD ? pads::ACT_PREV_TRACK : id == pads::FWD ? pads::ACT_NEXT_TRACK : 0;
  const int onHold = id == pads::PLAY ? pads::ACT_PAIR : id == pads::RWD ? pads::ACT_PREV_LOOK : id == pads::FWD ? pads::ACT_NEXT_LOOK : 0;
  if (b.touching != b.pressed && now - b.changedAt >= 30) {
    b.pressed = b.touching;
    if (b.pressed) {
      b.nextRepeatAt = now + 600;
      b.pressedAt = now;
      b.holdDone = false;
      return onPress;
    }
    return b.holdDone ? 0 : onRelease;
  }
  if (b.pressed && b.touching && rep && (int32_t)(now - b.nextRepeatAt) >= 0) {
    b.nextRepeatAt = now + 250;
    return onPress;
  }
  if (b.pressed && b.touching && !rep && !b.holdDone && now - b.pressedAt >= (id == pads::PLAY ? 3000u : 800u)) {
    b.holdDone = true;
    return onHold;
  }
  return 0;
}
static int newScan(New &b, pads::Dispatcher &d, const pads::Map &map, int id, bool touching, uint32_t now) {
  if (touching != b.touching) { b.touching = touching; b.changedAt = now; }
  if (b.touching != b.pressed && now - b.changedAt >= 30) {
    b.pressed = b.touching;
    return b.pressed ? d.press(id, map, now) : d.release(id);
  }
  return b.pressed && b.touching ? d.held(id, now) : 0;
}

static void testReplay() {
  gTest = "PM2 PM7 replay";
  uint32_t rng = 12345;
  int differ = 0, seen[256] = {};
  for (int start = 0; start < 2; ++start) {
    Old o[pads::COUNT] = {};
    New n[pads::COUNT] = {};
    pads::Dispatcher d;
    bool touch[pads::COUNT] = {};
    uint32_t until[pads::COUNT] = {};
    uint32_t now = start ? 0xFFFFFFFFu - 600000u : 0;  // the second run crosses the wrap of the clock
    for (int i = 0; i < pads::COUNT; ++i) until[i] = now;
    for (int k = 0; k < 400000; ++k) {
      rng = rng * 1664525u + 1013904223u;
      now += 10 + (rng >> 28) / 5;  // scans come a little late
      for (int id = 0; id < pads::COUNT; ++id) {
        if ((int32_t)(now - until[id]) >= 0) {
          rng = rng * 1664525u + 1013904223u;
          touch[id] = !touch[id];
          const uint32_t kind = (rng >> 24) % 4;  // a bounce, a tap, a hold, a long hold
          until[id] = now + (rng >> 8) % (kind == 0 ? 50 : kind == 1 ? 400 : kind == 2 ? 1200 : 4500);
        }
        const int a = oldScan(o[id], id, touch[id], now), b = newScan(n[id], d, pads::defaultMap(), id, touch[id], now);
        if (a != b) ++differ;
        ++seen[a];
      }
    }
  }
  CHECK(differ == 0, "the default map does exactly what the old code did");
  const int used[] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0B, 0x0C, 0xFF };
  for (int i = 0; i < 9; ++i) CHECK(seen[used[i]] > 100, "every old action occurred");
}

// Holds `pad` from t for `ms`, scanning every 10 ms; returns "action@time" of everything that ran
struct Ran { uint8_t action; uint32_t at; };
static std::vector<Ran> hold(pads::Dispatcher &d, int pad, const pads::Map &m, uint32_t t, uint32_t ms, const pads::Map *later = NULL) {
  std::vector<Ran> out;
  for (uint32_t e = 0; e <= ms; e += 10) {
    const pads::Map &now = later != NULL && e >= 100 ? *later : m;
    const uint8_t a = e == 0 ? d.press(pad, now, t) : e == ms ? d.release(pad) : d.held(pad, t + e);
    if (a != pads::ACT_NONE) { Ran r = { a, e }; out.push_back(r); }
  }
  return out;
}
static bool ran(const std::vector<Ran> &v, size_t i, uint8_t action, uint32_t at) {
  return i < v.size() && v[i].action == action && v[i].at == at;
}

static void testDispatcher() {
  using namespace pads;
  const uint32_t T = 0xFFFFFC00u;  // everything crosses the wrap of the clock
  Dispatcher d;
  std::vector<Ran> r;
  gTest = "PM3 PM7";
  Map m = mapOf("06 FF 0D 00 04 00 10 0F 00 0D 00 00");
  r = hold(d, RWD, m, T, 1200);
  CHECK(r.size() == 4 && ran(r, 0, ACT_BRIGHTER, 0) && ran(r, 1, ACT_BRIGHTER, 600) && ran(r, 2, ACT_BRIGHTER, 850) &&
        ran(r, 3, ACT_BRIGHTER, 1100), "a repeating tap: at once, 600 ms, every 250 ms, nothing at the release");
  r = hold(d, VDN, m, T, 400);
  CHECK(r.size() == 1 && ran(r, 0, ACT_SLEEP, 400), "with a hold, a tap runs at the release");
  r = hold(d, VDN, m, T, 5000);
  CHECK(r.size() == 1 && ran(r, 0, ACT_LIGHTS, 800), "the hold once, and then no tap");
  r = hold(d, VUP, m, T, 3000);
  CHECK(r.size() == 1 && ran(r, 0, ACT_BRIGHTER, 800), "a repeating action as a hold runs once");
  CHECK(hold(d, VUP, m, T, 300).empty(), "no tap, no action");
  CHECK(hold(d, MUTE, m, T, 5000).empty(), "a pad without actions");

  gTest = "PM5";
  r = hold(d, PLAY, m, T, 2990);
  CHECK(r.size() == 1 && ran(r, 0, ACT_MUTE, 2990), "Play's tap can be another action");
  for (int tap = 0; tap < 256; ++tap) for (int h = 0; h < 256; h += 5) {
    Map bad = m;  // not corrected: as if memory were damaged
    bad.pad[PLAY].tap = (uint8_t)tap;
    bad.pad[PLAY].hold = (uint8_t)h;
    r = hold(d, PLAY, bad, T, 3500);
    if (!(r.size() == 1 && ran(r, 0, ACT_PAIR, 3000))) { CHECK(false, "Play held 3 s always opens pairing"); return; }
  }
  CHECK(true, "Play held 3 s always opens pairing");

  gTest = "PM8";
  Map other = mapOf("02 FF 07 08 0F 00 04 00 0A 09 10 0F");
  r = hold(d, RWD, m, T, 1000, &other);
  CHECK(r.size() == 3 && ran(r, 2, ACT_BRIGHTER, 850), "a repeating press goes on as it began");
  r = hold(d, RWD, other, T, 1000, &m);
  CHECK(r.size() == 1 && ran(r, 0, ACT_PREV_MODE, 800), "a hold too");
  r = hold(d, RWD, other, T, 500, &m);
  CHECK(r.size() == 1 && ran(r, 0, ACT_NEXT_MODE, 500), "and a tap");

  gTest = "PM12";
  int pair = 0;
  for (uint32_t e = 0; e <= 3000; e += 10) {  // the finger also rests on Rwd, which comes and goes
    if ((e == 0 ? d.press(PLAY, m, T) : d.held(PLAY, T + e)) == ACT_PAIR) pair = (int)e;
    if (e % 500 == 0) d.press(RWD, other, T + e);
    else if (e % 500 == 400) d.release(RWD);
    else d.held(RWD, T + e);
  }
  CHECK(pair == 3000, "a neighbour does not delay Play's hold");

  gTest = "PM1 brightness";
  CHECK(stepBrightness(255, true) == 255 && stepBrightness(240, true) == 255 && stepBrightness(8, true) == 33, "up");
  CHECK(stepBrightness(8, false) == 8 && stepBrightness(30, false) == 8 && stepBrightness(255, false) == 230, "down");
}

static void testOverlays() {
  using namespace ledfx;
  gTest = "PM10 overlays";
  for (int off = 0; off < 2; ++off) {
    Renderer r(1);
    Inputs in = {};
    in.connected = in.playing = true;
    in.nowMs = 0xFFFFFF00u;
    Rgb o[NUM_LEDS];
    r.render(in, o);
    r.notify(off ? EVENT_SLEEP_OFF : EVENT_SLEEP_ON, in.nowMs);
    bool good = true;
    const uint32_t t0 = in.nowMs;
    for (uint32_t e = 0; e < OVERLAY_MS; e += 10) {
      in.nowMs = t0 + e;
      r.render(in, o);
      const int n = off ? 1 + (int)(8 * e / 1200) : 8 - (int)(8 * e / 1200);
      for (int i = 0; i < NUM_LEDS; ++i) {
        if (i < n ? !(o[i].r == 120 && o[i].g == 60 && o[i].b == 0) : (o[i].r | o[i].g | o[i].b) != 0) good = false;
      }
    }
    CHECK(good, "amber bar");
    in.nowMs = t0 + OVERLAY_MS;
    r.render(in, o);
    CHECK((o[0].r | o[0].g | o[0].b) == 0, "and gone");
  }
}

// SPEC-PADS PF
static pads::HoldStep hold2(pads::ForgetHold &h, uint32_t now, unsigned mask) {
  bool p[pads::COUNT];
  for (int i = 0; i < pads::COUNT; ++i) p[i] = (mask >> i) & 1;
  return h.scan(p, now);
}

static void testForgetHold() {
  using namespace pads;
  const unsigned A = 1u << RWD, B = 1u << MUTE;
  gTest = "PV7 the hold";
  for (int order = 0; order < 2; ++order) for (int wrap = 0; wrap < 2; ++wrap) {
    const uint32_t t0 = wrap ? 0xFFFFF000u : 5000u;
    const unsigned first = order ? B : A;
    ForgetHold h;
    CHECK(hold2(h, t0, first) == HOLD_NONE && !h.takes(RWD) && !h.takes(MUTE), "one pad is nothing");
    CHECK(hold2(h, t0 + 1000, A | B) == HOLD_STARTED && h.takes(RWD) && h.takes(MUTE) && !h.takes(PLAY), "begins");
    CHECK(hold2(h, t0 + 10999, A | B) == HOLD_NONE, "9999 ms");
    CHECK(hold2(h, t0 + 11000, A | B) == HOLD_DONE, "10000 ms");
    CHECK(hold2(h, t0 + 11010, A | B) == HOLD_NONE && hold2(h, t0 + 40000, A | B) == HOLD_NONE, "once");
    CHECK(hold2(h, t0 + 40010, A) == HOLD_NONE && h.takes(MUTE) && h.takes(RWD), "the release is taken too");
    CHECK(hold2(h, t0 + 40020, A) == HOLD_NONE && !h.takes(MUTE) && h.takes(RWD), "and then the pad is free");
    CHECK(hold2(h, t0 + 40100, A | B) == HOLD_NONE && !h.takes(MUTE), "a pad left over does not count");
    hold2(h, t0 + 40200, 0);
    hold2(h, t0 + 40210, 0);
    CHECK(hold2(h, t0 + 40300, A | B) == HOLD_STARTED, "both anew do");
    h.stop();
    CHECK(hold2(h, t0 + 60300, A | B) == HOLD_NONE && h.takes(RWD), "refused: never done, still taken");
  }
  ForgetHold late;
  hold2(late, 100, B);
  CHECK(hold2(late, 1101, A | B) == HOLD_NONE && !late.takes(RWD), "1001 ms apart");
  CHECK(hold2(late, 20000, A | B) == HOLD_NONE, "and never after");

  gTest = "PV7 cancelled";
  for (int i = 0; i < COUNT; ++i) {
    const bool own = i == RWD || i == MUTE;
    ForgetHold h;
    CHECK(hold2(h, 0, A | B) == HOLD_STARTED, "both in one scan");
    CHECK(hold2(h, 9990, own ? (A | B) & ~(1u << i) : A | B | (1u << i)) == HOLD_CANCELLED, "either released, or another pad");
    CHECK(h.takes(RWD) && h.takes(MUTE) && (own || !h.takes(i)), "only the two are taken");
    CHECK(hold2(h, 10000, A | B) == HOLD_NONE && hold2(h, 30000, A | B) == HOLD_NONE, "nothing more");
    ForgetHold o;
    if (!own) CHECK((hold2(o, 0, 1u << i), hold2(o, 10, A | B | (1u << i))) == HOLD_NONE, "not with a third pad down");
  }

  ForgetHold again;
  hold2(again, 0, A | B);
  CHECK(hold2(again, 100, A | B | 1u) == HOLD_CANCELLED && hold2(again, 200, A | B) == HOLD_NONE, "the third pad gone: still over");
  hold2(again, 300, A);
  hold2(again, 310, A);
  CHECK(hold2(again, 400, A | B) == HOLD_NONE && hold2(again, 10500, A | B) == HOLD_NONE, "one pad pressed anew is not enough");

  gTest = "PF2 no other pads";
  bool never = true;
  for (unsigned mask = 0; mask < 64; ++mask) {
    if (mask == (A | B)) continue;
    ForgetHold h;
    for (uint32_t t = 0; t < 30000; t += 10) if (hold2(h, t, mask) != HOLD_NONE) never = false;
  }
  CHECK(never, "only Rwd and Mute alone");

  gTest = "PF6 what the first press ran";
  Dispatcher d;
  d.press(MUTE, defaultMap(), 0);
  d.press(RWD, defaultMap(), 0);
  CHECK(d.atPress(MUTE) == ACT_MUTE && d.atPress(RWD) == ACT_NONE, "mute at once, Rwd waits");
}

// PV9: the hold and command 0x02 together, with the badge's own Forgetter
static void testForgetWatch() {
  using namespace pads;
  gTest = "PV9 0x02 during the hold";
  const unsigned both = 1u << RWD | 1u << MUTE;
  for (int endsAt = 0; endsAt < 3; ++endsAt) {  // never sent, over during the hold, over after it
    ForgetHold h;
    ForgetWatch w;
    pairing::Forgetter f;
    int starts = 0, running = 0, done = 0;
    uint32_t doneAt = 0;
    bool bonds = true, fRuns = false;
    for (uint32_t t = 0; t < 40000; t += 10) {
      const HoldStep step = hold2(h, t, both);
      if (step == HOLD_STARTED) w.holdBegins();
      if (step == HOLD_DONE) {
        const ForgetTell tell = w.holdDone(fRuns, bonds);
        if (tell == TELL_START) { f.start(t); fRuns = true; ++starts; }
        running += tell == TELL_START || tell == TELL_RUNNING;
        if (tell == TELL_DONE) { ++done; doneAt = t; }
      }
      if ((endsAt == 1 && t == 1000) || (endsAt == 2 && t == 9900)) { f.start(t); fRuns = true; ++starts; }
      pairing::ForgetInputs in = {};
      in.audioIdle = true;
      in.leBonds = in.classicBonds = bonds ? 1 : 0;
      const pairing::ForgetStep s = f.tick(t, in);
      if (s == pairing::FORGET_REMOVE_LE || s == pairing::FORGET_REMOVE_CLASSIC) bonds = false;
      if (s == pairing::FORGET_DONE) {
        fRuns = false;
        if (w.forgetEnded(true) == TELL_DONE) { ++done; doneAt = t; }
      }
    }
    CHECK(starts == 1, "one forget");
    CHECK(done == 1 && !bonds && !fRuns, "its end is shown once");
    CHECK(running == (endsAt == 1 ? 0 : 1) && (endsAt == 1 ? doneAt == 10000 : doneAt > 10000), "when the hold is over");
  }

  gTest = "PV9 the other ends";
  ForgetWatch w;
  CHECK(w.forgetEnded(true) == TELL_NOTHING, "nobody holds: nothing");
  w.holdBegins();
  CHECK(w.holdDone(false, true) == TELL_START, "one that ended before does not count");
  CHECK(w.forgetEnded(false) == TELL_FAILED && w.forgetEnded(true) == TELL_NOTHING, "failed, once");
  w.holdBegins();
  CHECK(w.forgetEnded(false) == TELL_NOTHING && w.holdDone(false, true) == TELL_FAILED, "failed during the hold");
  CHECK(w.forgetEnded(true) == TELL_NOTHING, "and that was all");
  w.holdBegins();
  w.forgetEnded(true);
  CHECK(w.holdDone(false, true) == TELL_START, "a phone paired since");
  w.drop();
  CHECK(w.forgetEnded(true) == TELL_NOTHING, "refused: nothing to show later");
  w.holdBegins();
  w.forgetEnded(true);
  w.drop();
  CHECK(w.forgetEnded(true) == TELL_NOTHING, "cancelled");
  w.holdBegins();
  CHECK(w.holdDone(false, false) == TELL_START, "the next hold starts afresh");
  w.drop();
  w.holdBegins();
  w.forgetEnded(true);
  CHECK(w.holdDone(true, true) == TELL_RUNNING, "a second 0x02 still runs");
  CHECK(w.forgetEnded(true) == TELL_DONE, "and its end is shown");
}

static void testForgetPictures() {
  using namespace ledfx;
  gTest = "PV8 pictures";
  CHECK(pads::FORGET_HOLD_MS == ledfx::FORGET_HOLD_MS, "one length");
  const uint32_t t0 = 0xFFFFFF00u;
  const int at[7] = { 0, 1249, 1250, 8749, 8750, 9999, 20000 }, lit[7] = { 8, 8, 7, 2, 1, 1, 1 };
  Renderer r(1);
  Inputs in = {};
  Rgb o[NUM_LEDS];
  in.nowMs = t0;
  r.render(in, o);
  r.setPairing(true);
  in.connected = true;  // the link flash
  r.notify(EVENT_BONDED, t0);
  r.showForget(FORGET_HOLDING, t0);
  for (int k = 0; k < 7; ++k) {
    in.nowMs = t0 + at[k];
    r.render(in, o);
    bool good = r.forgetShown();
    for (int i = 0; i < NUM_LEDS; ++i) good = good && o[i].r == (i < lit[k] ? 160 : 0) && o[i].g == 0 && o[i].b == 0;
    CHECK(good, "the bar");
  }
  const ForgetPicture p[4] = { FORGET_RUNNING, FORGET_DONE, FORGET_CANCELLED, FORGET_REFUSED };
  const Rgb c[4] = { { 40, 40, 40 }, { 85, 85, 85 }, { 120, 60, 0 }, { 160, 0, 0 } };
  for (int k = 0; k < 4; ++k) {
    r.showForget(p[k], t0);
    bool good = true;
    for (uint32_t e = 0; e < 1200; e += 10) {
      in.nowMs = t0 + e;
      r.render(in, o);
      const bool on = !(p[k] == FORGET_DONE || p[k] == FORGET_REFUSED) || e % 400 < 200;
      for (int i = 0; i < NUM_LEDS; ++i) {
        good = good && o[i].r == (on ? c[k].r : 0) && o[i].g == (on ? c[k].g : 0) && o[i].b == (on ? c[k].b : 0);
        good = good && o[i].r + o[i].g + o[i].b <= MAX_PIXEL_SUM;
      }
    }
    CHECK(good, "its colour and rhythm");
    in.nowMs = t0 + 1200;
    r.render(in, o);
    CHECK(r.forgetShown() == (p[k] == FORGET_RUNNING), "gone at 1200 ms, except while it runs");
    CHECK(p[k] == FORGET_RUNNING || (o[0].r == 0 && o[0].g == 0 && o[0].b > 0), "back to the pairing pulse");
  }
}

int main() {
  testProtocol();
  testCorrect();
  testReplay();
  testDispatcher();
  testOverlays();
  testForgetHold();
  testForgetWatch();
  testForgetPictures();
  printf("%d passed, %d failed\n", gPass, gFail);
  return gFail != 0;
}
