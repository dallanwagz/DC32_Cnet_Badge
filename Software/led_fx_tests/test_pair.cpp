// Host tests for one-step audio pairing (SPEC-PAIR.md)
#include "badge_pair.h"
#include "badge_player.h"
#include <stdio.h>
#include <string.h>

using namespace pairing;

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
static bool encodes(uint8_t key, uint8_t audio, uint8_t page, uint8_t result, uint8_t wait, const char *want) {
  const AudioLink a = { key, audio, page, result, wait };
  uint8_t out[AUDIO_LINK_LEN];
  encodeAudioLink(a, out);
  return eqHex(out, sizeof(out), want);
}
static bool decodes(const char *s, AudioLink *out) {
  uint8_t in[16];
  size_t n = hex(s, in);
  return decodeAudioLink(in, n, out);
}

static void offer() {
  gTest = "KV1/KV2 offer";
  const OfferInputs good = { true, true, false, 0, 0, true, false };
  CHECK(offerAudioKey(good) == OFFER_YES, "all conditions hold");
  CHECK(keysFor(OFFER_YES) == 0x0B, "KV1 offered");
  for (int o = OFFER_OFF; o <= OFFER_AUDIO_BUSY; ++o) {
    CHECK(keysFor((Offer)o) == 0x03, "KV1 not offered");
    CHECK(strstr(offerText((Offer)o), "with the audio key") == NULL, "the log says so");
  }
  // Exhaustive: exactly one of all combinations offers the key
  int offers = 0;
  for (int m = 0; m < 32; ++m) {
    for (int bonds = -1; bonds <= 2; ++bonds) {
      for (int links = 0; links <= 2; ++links) {
        const OfferInputs in = { (m & 1) != 0, (m & 2) != 0, (m & 4) != 0, bonds, links, (m & 8) != 0, (m & 16) != 0 };
        if (offerAudioKey(in) != OFFER_YES) continue;
        ++offers;
        CHECK(in.usable && in.windowOpen && !in.failed && (bonds == 0 || (bonds == 1 && in.bondIsTheirs)) && links == 0 && in.audioIdle, "only when all hold");
      }
    }
  }
  CHECK(offers == 3, "KV2, KV21: no bond (theirs or not is all the same), or only theirs");
  OfferInputs in = good;
  in.classicBonds = -1;
  CHECK(offerAudioKey(in) == OFFER_HAS_BOND, "an unreadable bond list counts as a bond");

  gTest = "K4 SDK";
  uint8_t cfg[SDK_CONFIG_LEN];
  hex("0D 04 0F 0F 10 07 00 00", cfg);
  CHECK(knownSdkConfig(cfg), "the pinned one");
  for (size_t i = 0; i < SDK_CONFIG_LEN; ++i) {
    cfg[i] ^= 1;
    CHECK(!knownSdkConfig(cfg), "any other byte");
    cfg[i] ^= 1;
  }
}

static void offerEnds() {
  gTest = "K5 end";
  const uint8_t phone[6] = { 1, 2, 3, 4, 5, 6 }, other[6] = { 6, 5, 4, 3, 2, 1 };
  CHECK(endsOffer(phone, phone, false) && endsOffer(phone, phone, true), "its own phone");
  CHECK(!endsOffer(other, phone, true), "a known phone coming back does not reopen Classic");
  CHECK(endsOffer(other, phone, false), "an address of no link is the pairing's");
}

static void value() {
  gTest = "KV3..KV6 AUDIO_LINK";
  CHECK(encodes(KEY_STORED, AUDIO_NONE, PAGE_NONE, 0, 0, "01 02 00 00 00 00 00"), "KV3");
  CHECK(encodes(KEY_STORED, AUDIO_CONNECTING, PAGE_CALLING, 0, 30, "01 02 01 01 00 1E 00"), "KV4");
  CHECK(encodes(KEY_NONE, AUDIO_NONE, PAGE_FAILED, RESULT_NO_KEY, 0, "01 01 00 03 06 00 00"), "KV5");
  AudioLink a;
  CHECK(decodes("01 02 00 03 05 0F AA", &a) && a.key == KEY_STORED && a.page == PAGE_FAILED &&
    a.result == RESULT_NO_ANSWER && a.waitSeconds == 15, "KV6 longer");
  CHECK(decodes("01 09 09 09 09 00", &a) && !a.key && !a.audio && !a.page && !a.result, "KV6 unknown values");
  CHECK(!decodes("00 02 00 00 00 00", &a) && !decodes("01 02 00 00 00", &a), "KV6 rejected");

  gTest = "K11 notify";
  const uint8_t was[AUDIO_LINK_LEN] = { 1, 2, 0, 0, 0, 30 };
  for (int i = 0; i < AUDIO_LINK_LEN; ++i) {
    uint8_t now[AUDIO_LINK_LEN];
    memcpy(now, was, sizeof(now));
    now[i]++;
    CHECK(worthNotifying(was, now) == (i != 5), "every byte but the countdown");
  }

  gTest = "K8 audio";
  const uint8_t me[6] = { 1, 2, 3, 4, 5, 6 }, other[6] = { 1, 2, 3, 4, 5, 7 };
  CHECK(audioFor(false, false, true, me, me) == AUDIO_NONE, "none, whoever was last");
  CHECK(audioFor(false, true, true, me, me) == AUDIO_CONNECTING, "connecting");
  CHECK(audioFor(true, false, true, me, me) == AUDIO_THIS_PHONE, "this phone");
  CHECK(audioFor(true, false, true, me, other) == AUDIO_OTHER, "another");
  CHECK(audioFor(true, false, false, me, me) == AUDIO_OTHER, "not known to be this one");

  gTest = "KV7/KV8 player";
  const player::State st = { player::CAPABILITIES, player::SLEEP_OFF, 0, 0, false, false, 0 };
  uint8_t p[player::STATE_LEN];
  player::encodeState(st, p);
  CHECK(eqHex(p, sizeof(p), "01 FF 07 00 00 00 00 00 00 00 00"), "KV7");
  CHECK((player::CAPABILITIES & ~player::CAP_PAIRING) == 0x4FF, "K9 with the feature off");
  player::Command c;
  const uint8_t page[] = { 0x27, 0 };
  CHECK(player::parseCommand(page, 1, &c) && c.op == player::OP_AUDIO_PAGE, "KV8 exact length");
  CHECK(!player::parseCommand(page, 2, &c), "KV8 longer");
}

static const PageInputs OK = { false, true, true, true };

static AudioLink shown(const Pager &p, uint32_t now, uint16_t conn) {
  AudioLink a = {};
  p.show(now, conn, &a);
  return a;
}

static void pageFrom(uint32_t t) {
  gTest = "K10 page";
  Pager p;
  CHECK(shown(p, t, 1).page == PAGE_NONE && shown(p, t, 1).waitSeconds == 0, "nothing yet");
  CHECK(p.request(t, 1, OK) == RESULT_NONE && p.calling(), "the first one runs");
  CHECK(shown(p, t, 1).page == PAGE_CALLING && shown(p, t, 1).waitSeconds == 30, "shown to its phone");
  CHECK(shown(p, t, 2).page == PAGE_NONE && shown(p, t, 2).waitSeconds == 30, "another sees only the wait");
  CHECK(p.request(t + 10, 2, OK) == RESULT_AUDIO_BUSY && shown(p, t + 10, 1).page == PAGE_CALLING, "one at a time");
  CHECK(!p.tick(t + 14999) && p.calling(), "still in time");
  CHECK(p.tick(t + 15000) && !p.calling(), "KV9 out of time");
  CHECK(!p.tick(t + 15001), "said once");
  CHECK(shown(p, t + 15001, 1).page == PAGE_FAILED && shown(p, t + 15001, 1).result == RESULT_NO_ANSWER, "failed");
  CHECK(p.request(t + 29999, 1, OK) == RESULT_TOO_SOON, "KV9 too soon");
  CHECK(shown(p, t + 29999, 1).waitSeconds == 1, "rounded up");
  p.tick(t + 30000);
  CHECK(p.request(t + 30000, 1, OK) == RESULT_NONE, "KV9 a refusal does not restart the 30 s");
  p.connected();
  CHECK(!p.calling() && shown(p, t + 30100, 1).page == PAGE_CONNECTED, "connected");
  CHECK(!p.tick(t + 50000), "a page that worked does not time out");
  CHECK(!p.ended() && shown(p, t + 50000, 1).page == PAGE_NONE, "the music went: not a failed page");
  CHECK(p.request(t + 60000, 1, OK) == RESULT_NONE && p.ended(), "refused by the phone");
  CHECK(shown(p, t + 60100, 1).result == RESULT_NO_ANSWER, "reason");
  p.forget(1);
  CHECK(shown(p, t + 60200, 1).page == PAGE_NONE, "a new link with an old number starts clean");
  CHECK(shown(p, t + 60200, 1).waitSeconds > 0, "but the wait is the badge's");
}

static void page() {
  pageFrom(1000);
  pageFrom(0);
  pageFrom(0xFFFFFFFFu - 14000u);  // KV9 across the wrap
  pageFrom(0xFFFFFFFFu - 29000u);

  gTest = "K10 order";
  // Everything wrong at once; put right one after the other
  PageInputs in = { true, false, false, false };
  Pager p;
  CHECK(p.request(0, 1, in) == RESULT_UPDATING, "update first");
  in.updating = false;
  CHECK(p.request(0, 1, in) == RESULT_AUDIO_BUSY, "then audio");
  in.audioIdle = true;
  CHECK(p.request(0, 1, in) == RESULT_NO_ADDRESS, "then the address");
  in.identityKnown = true;
  CHECK(p.request(0, 1, in) == RESULT_NO_KEY, "then the key");
  in.keyStored = true;
  CHECK(p.request(0, 1, in) == RESULT_NONE, "refusals started no wait");

  gTest = "K10 long after";
  p.ended();
  for (uint32_t t = 0; t < 0xF0000000u; t += 0x08000000u) p.tick(t);
  CHECK(p.request(100, 1, OK) == RESULT_NONE, "seven weeks later the clock is not mistaken for too soon");

  gTest = "K14 who";
  CHECK(!strcmp(startedBy(true, false), "badge page") && !strcmp(startedBy(true, true), "badge page"), "page");
  CHECK(!strcmp(startedBy(false, true), "badge reconnect"), "by itself");
  CHECK(!strcmp(startedBy(false, false), "phone"), "phone");
}

// A badge whose bonds go away when they are told to, unless `stuck`; the links close `closeMs` after they are told to
struct Badge {
  ForgetInputs in;
  uint32_t closeMs;
  bool stuckLe, stuckClassic;
  int closes, le, classic;
  bool closedBeforeLe, leBeforeClassic;
  uint32_t endedAfter;
};
static ForgetStep runForget(Badge &b, uint32_t t0, uint32_t limit = 60000) {
  Forgetter f;
  f.start(t0);
  bool closing = false;
  uint32_t closeAt = 0, quietSince = 0;
  for (uint32_t t = 0; t <= limit; t += 50) {
    if (closing && t - closeAt >= b.closeMs && (b.in.leLinks || b.in.classicLinks || !b.in.audioIdle)) {
      b.in.leLinks = b.in.classicLinks = 0;
      b.in.audioIdle = true;
      quietSince = t;
    }
    const ForgetStep s = f.tick(t0 + t, b.in);
    if (s == FORGET_CLOSE) {
      ++b.closes;
      if (!closing) closeAt = t;
      closing = true;
    } else if (s == FORGET_REMOVE_LE) {
      ++b.le;
      b.closedBeforeLe = b.in.leLinks == 0 && b.in.classicLinks == 0 && b.in.audioIdle && t - quietSince >= FORGET_SETTLE_MS;
      if (!b.stuckLe) b.in.leBonds = 0;
    } else if (s == FORGET_REMOVE_CLASSIC) {
      ++b.classic;
      b.leBeforeClassic = b.in.leBonds == 0;
      if (!b.stuckClassic) b.in.classicBonds = 0;
    } else if (s != FORGET_NOTHING) {
      b.endedAfter = t;
      CHECK(!f.running(), "over");
      CHECK(f.tick(t0 + t + 50, b.in) == FORGET_NOTHING, "nothing after the end");
      return s;
    }
  }
  return FORGET_NOTHING;
}

static void forget() {
  gTest = "KV10 forget";
  const uint32_t starts[] = { 0, 1000, 0xFFFFFFFFu - 200u };  // also across the wrap
  for (uint32_t t0 : starts) {
    Badge b = { { 1, 1, false, 2, 4 }, 400, false, false, 0, 0, 0, false, false, 0 };
    CHECK(runForget(b, t0) == FORGET_DONE, "done");
    CHECK(b.closes == 1 && b.le == 1 && b.classic == 1, "each step once");
    CHECK(b.closedBeforeLe && b.leBeforeClassic, "links, then LE, then Classic");
    CHECK(b.endedAfter < 1500, "quick");
  }
  gTest = "KV10 nothing to forget";
  Badge none = { { 0, 0, true, 0, 0 }, 0, false, false, 0, 0, 0, false, false, 0 };
  CHECK(runForget(none, 5) == FORGET_DONE && none.closes == 1 && none.le == 0 && none.classic == 0, "only closes");

  gTest = "KV11 slow link";
  Badge slow = { { 1, 0, true, 1, 0 }, 6000, false, false, 0, 0, 0, false, false, 0 };
  CHECK(runForget(slow, 0) == FORGET_DONE && slow.closes >= 6 && slow.closedBeforeLe, "waits and asks again");

  gTest = "KV11 link that never ends";
  Badge never = { { 1, 0, true, 1, 1 }, 1000000, false, false, 0, 0, 0, false, false, 0 };
  CHECK(runForget(never, 0) == FORGET_GAVE_UP, "gives up");
  CHECK(never.in.leBonds == 0 && never.in.classicBonds == 0, "but the bonds are gone");
  CHECK(never.endedAfter <= 40000, "in time for the update's health check");

  gTest = "KV12 bonds that stay";
  for (int which = 0; which < 2; ++which) {
    Badge b = { { 0, 0, true, 1, 1 }, 0, which == 0, which == 1, 0, 0, 0, false, false, 0 };
    CHECK(runForget(b, 0) == FORGET_GAVE_UP, "never says done");
    CHECK((which == 0 ? b.le : b.classic) == FORGET_ROUNDS, "three tries");
    CHECK((which == 0 ? b.in.classicBonds : b.in.leBonds) == 0, "the other kind is still removed");
  }
  Badge unread = { { 0, 0, true, -1, 0 }, 0, true, false, 0, 0, 0, false, false, 0 };
  CHECK(runForget(unread, 0) == FORGET_GAVE_UP, "a count that cannot be read is not zero");

  gTest = "KV13 a phone comes back in between";
  Forgetter f;
  ForgetInputs in = { 0, 0, true, 1, 0 };
  f.start(0);
  CHECK(f.tick(0, in) == FORGET_CLOSE && f.tick(50, in) == FORGET_NOTHING && f.tick(400, in) == FORGET_REMOVE_LE, "up to the removal");
  in.leLinks = 1;
  in.leBonds = 0;
  CHECK(f.tick(450, in) == FORGET_NOTHING && f.running(), "a new round, not done");
  CHECK(f.tick(500, in) == FORGET_CLOSE, "and it is closed");
}

static const ReconnectInputs QUIET = { false, false, true, false, false, false };

static void reconnect() {
  const uint32_t starts[] = { 0, 1000, 0xFFFFFFFFu - 9000u };  // also across the wrap
  for (uint32_t t0 : starts) {
    gTest = "KV14 nobody answers";
    static const uint32_t CALLS[] = { 2000, 10120, 20240, 35360, 55480 };
    Reconnector r;
    CHECK(r.tick(t0, QUIET) == RECONNECT_NOTHING && !r.running(), "nothing before start");
    r.start(t0);
    int calls = 0;
    uint32_t calledAt = 0, over = 0;
    for (uint32_t t = 0; t <= 200000; t += 10) {
      ReconnectInputs in = QUIET;
      if (r.calling()) {
        in.audioIdle = false;
        in.wentDown = t - calledAt >= 5120;
      }
      const ReconnectStep s = r.tick(t0 + t, in);
      if (s == RECONNECT_CALL) {
        CHECK(calls < 5 && t == CALLS[calls], "when");
        ++calls;
        calledAt = t;
        CHECK(r.call() == calls, "number");
      } else if (s == RECONNECT_NO_ANSWER) {
        CHECK(calls < 5 && r.pauseMs() == CALLS[calls] - t, "says when the next one is");
      } else if (s != RECONNECT_NOTHING) {
        CHECK(s == RECONNECT_GAVE_UP && !over, "gives up once");
        over = t;
      }
    }
    CHECK(calls == 5 && over == 60600 && !r.running(), "five calls in about a minute");

    gTest = "KV15 the stack says nothing";
    r.start(t0);
    CHECK(r.tick(t0 + 2000, QUIET) == RECONNECT_CALL, "call");
    ReconnectInputs busy = QUIET;
    busy.audioIdle = false;
    CHECK(r.tick(t0 + 16999, busy) == RECONNECT_NOTHING, "still waiting");
    CHECK(r.tick(t0 + 17000, busy) == RECONNECT_NO_ANSWER, "15 s");
    CHECK(r.tick(t0 + 75000, busy) == RECONNECT_NOTHING, "another connection is being made");
    CHECK(r.tick(t0 + 75001, QUIET) == RECONNECT_GAVE_UP && !r.running(), "too late for another");
  }

  gTest = "KV18 the phone may still hold the old link";
  for (uint32_t t0 : starts) {
    static const uint32_t CALLS[] = { 20000, 28120, 38240, 53360, 73480 };
    Reconnector r;
    r.start(t0, true);
    CHECK(r.pauseMs() == 20000, "says when the first one is");
    int calls = 0;
    uint32_t calledAt = 0, over = 0;
    for (uint32_t t = 0; t <= 200000; t += 10) {
      ReconnectInputs in = QUIET;
      if (r.calling()) {
        in.audioIdle = false;
        in.wentDown = t - calledAt >= 5120;
      }
      const ReconnectStep s = r.tick(t0 + t, in);
      if (s == RECONNECT_CALL) {
        CHECK(calls < 5 && t == CALLS[calls], "when");
        ++calls;
        calledAt = t;
      }
      if (s == RECONNECT_GAVE_UP) over = t;
    }
    CHECK(calls == 5 && over == 78600 && !r.running(), "all five calls fit");

    r.start(t0, true);
    ReconnectInputs up = QUIET;
    up.cameUp = true;
    CHECK(r.tick(t0 + 5000, up) == RECONNECT_CONNECTED && !r.running(), "the phone was first");
    r.start(t0);
    CHECK(r.tick(t0 + 1999, QUIET) == RECONNECT_NOTHING && r.tick(t0 + 2000, QUIET) == RECONNECT_CALL, "without it as before");

    gTest = "KV19 refused, the stack waits";
    r.start(t0);
    ReconnectInputs waits = QUIET;
    waits.audioIdle = false;
    CHECK(r.tick(t0 + 2000, QUIET) == RECONNECT_CALL, "call 1");
    CHECK(r.tick(t0 + 17000, waits) == RECONNECT_NO_ANSWER, "failed");
    bool quiet = true;
    for (uint32_t t = 17010; t < 62000; t += 10) quiet = quiet && r.tick(t0 + t, waits) == RECONNECT_NOTHING;
    CHECK(quiet && r.running(), "no call into the wait");
    ReconnectInputs down = QUIET;
    down.wentDown = true;
    CHECK(r.tick(t0 + 62000, down) == RECONNECT_CALL && r.call() == 2, "call 2 at once");
    gTest = "KV18 the phone may still hold the old link";
  }

  gTest = "KV16 what ends it";
  for (int calling = 0; calling < 2; ++calling) {
    for (int what = 0; what < 4; ++what) {
      Reconnector r;
      r.start(0);
      if (calling) CHECK(r.tick(2000, QUIET) == RECONNECT_CALL, "call");
      ReconnectInputs in = QUIET;
      ReconnectStep want = RECONNECT_NOTHING;
      if (what == 0) { in.cameUp = in.wentDown = true; want = RECONNECT_CONNECTED; }  // up and down between two looks
      if (what == 1) { in.updating = true; want = RECONNECT_UPDATING; }
      if (what == 2) { in.refused = in.wentDown = true; want = calling ? RECONNECT_REFUSED : RECONNECT_NOTHING; }
      if (what == 3) r.stop();
      CHECK(r.tick(1999 + 2 * calling, in) == want, "the reason");
      const bool goesOn = what == 2 && !calling;  // an older refusal is not this call's
      CHECK(r.running() == goesOn, "over");
      if (!goesOn) CHECK(r.tick(60000, QUIET) == RECONNECT_NOTHING, "nothing follows");
    }
  }
  gTest = "KV16 what delays it";
  for (int what = 0; what < 2; ++what) {
    Reconnector r;
    r.start(0);
    ReconnectInputs in = QUIET;
    if (what == 0) in.pairing = true;
    else in.audioIdle = false;
    CHECK(r.tick(2000, in) == RECONNECT_NOTHING && r.tick(30000, in) == RECONNECT_NOTHING, "waits");
    CHECK(r.tick(30001, QUIET) == RECONNECT_CALL && r.call() == 1, "then calls");
  }

  gTest = "K8 reconnecting";
  AudioLink a = { KEY_STORED, 0, 0, 0, 0, 1 };
  uint8_t one[AUDIO_LINK_LEN], two[AUDIO_LINK_LEN];
  encodeAudioLink(a, one);
  CHECK(one[6] == 1, "KV3 byte 6");
  a.waitSeconds = 9;
  encodeAudioLink(a, two);
  CHECK(!worthNotifying(one, two), "the seconds alone are not told");
  a.reconnecting = 0;
  encodeAudioLink(a, two);
  CHECK(worthNotifying(one, two), "the end is told");
  AudioLink d;
  CHECK(decodes("01 02 00 00 00 00 01 77", &d) && d.reconnecting == 1, "KV6 an eighth byte");
  CHECK(decodes("01 02 00 00 00 00 05", &d) && !d.reconnecting && decodes("01 02 00 00 00 00", &d) && !d.reconnecting, "KV6 unknown or missing");
}

static void classicLinks() {
  const uint8_t a[6] = { 1, 2, 3, 4, 5, 6 }, b[6] = { 1, 2, 3, 4, 5, 7 };
  uint8_t got[6];
  gTest = "KV20 the links that are up";
  ClassicLinks t;
  CHECK(t.count() == 0 && !t.down(a) && !t.toClose(got) && !t.at(0, got) && !t.at(-1, got) && !t.at(ClassicLinks::MAX, got), "none");
  t.up(a);
  t.up(a);
  CHECK(t.count() == 1, "the same phone counts once");
  t.up(b);
  CHECK(t.count() == 2 && t.down(a) && t.count() == 1 && !t.down(a), "one of two goes down, once");
  int seen = 0;
  for (int i = 0; i < ClassicLinks::MAX; ++i) seen += t.at(i, got) && memcmp(got, b, 6) == 0;
  CHECK(seen == 1, "the other stays");

  gTest = "KV20 closing before a restart";
  CHECK(t.toClose(got) && memcmp(got, b, 6) == 0 && !t.toClose(got) && t.count() == 1, "asked once, and still up until the stack dropped it");
  t.up(a);
  CHECK(t.toClose(got) && memcmp(got, a, 6) == 0 && !t.toClose(got), "one that comes up meanwhile too");
  CHECK(t.down(b), "the closed link went down");
  t.up(b);
  CHECK(t.toClose(got) && memcmp(got, b, 6) == 0, "a new link of the same phone is asked again");
  t.down(a);
  t.down(b);
  // What the badge does with it: the mark is there exactly while a link is up, and decides about the first call
  for (int held = 0; held < 2; ++held) {
    if (held) t.up(a);
    Reconnector r;
    r.start(0, t.count() != 0);
    CHECK(r.pauseMs() == (held ? 20000u : 2000u), "the first call");
  }

  gTest = "KV20 a full table";
  ClassicLinks full;
  uint8_t c[6] = { 9, 9, 9, 9, 9, 0 };
  for (c[5] = 0; c[5] < 6; ++c[5]) full.up(c);
  CHECK(full.count() == ClassicLinks::MAX, "keeps the first ones");
}

static const char *IRK = "9b 7d 39 0a a6 10 10 34 05 ad c8 57 a3 34 02 ec";  // lowest byte first
// Knows one block: the sample data of the Bluetooth Core specification
static void sampleAes(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
  const bool sample = eqHex(key, 16, "ec 02 34 a3 57 c8 ad 05 34 10 10 a6 0a 39 7d 9b") &&
    eqHex(in, 16, "00 00 00 00 00 00 00 00 00 00 00 00 00 70 81 94");
  memset(out, 0xEE, 16);
  if (sample) hex("15 9d 5f b7 2e be 23 11 a4 8c 1b dc c4 0d fb aa", out);
}

static Bond bond(uint8_t addr, uint8_t identity) {  // identity 0: none
  Bond b;
  memset(&b, 0, sizeof(b));
  memset(b.addr, addr, 6);
  b.hasIdentity = identity != 0;
  memset(b.identity, identity, 6);
  return b;
}

static void whoAsks() {
  gTest = "KV22 which phone is behind an address";
  uint8_t irk[16], addr[6];
  hex(IRK, irk);
  hex("70 81 94 0d fb aa", addr);
  CHECK(resolves(addr, irk, sampleAes), "sample data");
  addr[5] ^= 1;
  CHECK(!resolves(addr, irk, sampleAes), "another hash");
  addr[5] ^= 1;
  addr[0] = 0xF0;
  CHECK(!resolves(addr, irk, sampleAes), "a static random address");
  addr[0] = 0x70;
  Bond b[3] = { bond(1, 0), bond(2, 0xA2), bond(3, 0xA3) };
  memcpy(b[2].irk, irk, 16);
  CHECK(bondOf(b, 3, addr, sampleAes) == 2, "by the identity key");
  CHECK(bondOf(b, 3, b[1].addr, sampleAes) == 1, "by the address it is filed under");
  CHECK(bondOf(b, 3, b[1].identity, sampleAes) == 1, "by the identity address");
  CHECK(bondOf(b, 2, addr, sampleAes) == -1 && bondOf(b, 0, addr, sampleAes) == -1, "nobody");
  b[2].hasIdentity = false;
  CHECK(bondOf(b, 3, addr, sampleAes) == -1, "no identity, no key to try");
}

static void oneBondEach() {
  gTest = "KV23 one phone, one LE bond";
  const Bond b[4] = { bond(1, 0xAA), bond(2, 0xAA), bond(3, 0xBB), bond(4, 0xAA) };
  for (int i = 0; i < 4; ++i) {
    CHECK(superseded(b, 4, i, NULL) == (i == 1 || i == 3), "the newest stays");
    CHECK(superseded(b, 4, i, b[3].addr) == (i == 0 || i == 1), "the one just paired stays");
    CHECK(superseded(b, 4, i, b[2].addr) == (i == 1 || i == 3), "another phone's pairing changes nothing");
  }
  const Bond none[2] = { bond(1, 0), bond(2, 0) };
  CHECK(!superseded(none, 2, 0, NULL) && !superseded(none, 2, 1, NULL), "without an identity");
}

static void admission() {
  gTest = "KV24 one pairing at a time";
  Admission a;
  a.ask(1000, true, true);
  CHECK(a.granted() && a.offered() && !a.poll(1100, true, 35000), "runs");
  a.ask(2000, true, false);
  CHECK(a.offered() && a.askedAt() == 1000, "a second request changes nothing");
  CHECK(a.poll(36000, true, 35000) && !a.granted() && !a.offered() && !a.withdrawn(), "silent for 35 s");
  Admission::End e = a.ended(false);
  CHECK(!e.wasOffered && !e.paired, "its late end is nobody's");
  a.ask(40000, true, true);
  e = a.ended(false);
  CHECK(e.wasOffered && a.withdrawn(), "the second in a row withdraws the offer; the late end did not count");
  a.windowOpened();
  CHECK(a.withdrawn(), "in the next window too");
  a.ask(50000, true, false);
  a.ended(false);
  a.windowOpened();
  CHECK(!a.withdrawn(), "until one without the audio key has failed as well");
  a.ask(60000, true, true);
  a.gotKeys();
  a.ended(false);
  CHECK(a.withdrawn(), "after the keys: at once");
  Admission b;
  b.ask(0xFFFFFF00u, true, true);
  CHECK(!b.poll(0x100, true, 35000) && b.poll(0x100, false, 35000), "over the clock's end; no link, no pairing");
  b.ask(1, false, true);
  CHECK(!b.granted() && !b.offered() && !b.ended(true).paired, "a closed window lets nobody in");
}

static void bondCare() {
  gTest = "KV25 when bonds are looked after";
  for (int m = 0; m < 256; ++m) {
    const CareInputs in = { (m & 1) != 0, (m & 2) != 0, (m & 4) != 0, (m & 8) != 0, (m & 16) != 0, (m & 32) != 0, (m & 64) != 0, (m & 128) != 0 };
    BondCare c;
    const CareStep s = c.next(CARE_QUIET_MS, in);
    if (in.held) CHECK(s == CARE_NOTHING, "never during an update or a forget");
    if (in.pairing) CHECK(s == CARE_NOTHING || s == CARE_PUT_BACK, "nothing is deleted while somebody pairs");
    if (in.classicBusy) CHECK(s != CARE_REPLACE_CLASSIC && s != CARE_RELOAD, "Classic is in use");
    if (in.anyLeLink) CHECK(s != CARE_RELOAD, "LE is in use");
    if (!in.held && in.putBack) CHECK(s == CARE_PUT_BACK, "first of all");
    if (!in.putBack && !in.paired && !in.oldClassic && !in.reload) CHECK(s == CARE_NOTHING, "nothing to do");
  }
  BondCare c;
  CareInputs in = {};
  in.reload = in.anyLeLink = true;
  CHECK(c.next(5000, in) == CARE_NOTHING, "a link");
  in.anyLeLink = false;
  CHECK(c.next(5000 + CARE_QUIET_MS - 1, in) == CARE_NOTHING && c.next(5000 + CARE_QUIET_MS, in) == CARE_RELOAD, "300 ms after it");
}

static void failedPairings() {
  gTest = "KV24 what a failed pairing means";
  CHECK(!withdrawsOffer(false, 1), "nobody answered the question");
  CHECK(withdrawsOffer(false, 2), "twice");
  CHECK(withdrawsOffer(true, 1), "after the keys");
  CHECK(strstr(failText(0x55), "phone") != NULL && strstr(failText(0x56), "refused") != NULL, "F15");
  CHECK(strcmp(failText(0xEE), "other") == 0, "unknown");
}

int main() {
  classicLinks();
  forget();
  reconnect();
  offer();
  whoAsks();
  oneBondEach();
  admission();
  bondCare();
  failedPairings();
  offerEnds();
  value();
  page();
  printf("%d passed, %d failed\n", gPass, gFail);
  return gFail ? 1 : 0;
}
