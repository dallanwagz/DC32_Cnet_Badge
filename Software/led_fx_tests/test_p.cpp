// Player link (SPEC-PLAYER.md): vectors NV1..NV8, the command queue, metadata batching, frame scheduling, sleep timer,
// the key trace
#include <stdio.h>
#include <string.h>
#include <string>
#include "badge_player.h"

using namespace player;

static int g_passed = 0, g_failed = 0;
#define CHECK(cond, msg) do { if (cond) ++g_passed; else { ++g_failed; printf("FAIL %s (line %d)\n", msg, __LINE__); } } while (0)

static std::string hex(const uint8_t *d, size_t n) {
  std::string s;
  char b[4];
  for (size_t i = 0; i < n; ++i) { snprintf(b, sizeof b, i ? " %02X" : "%02X", d[i]); s += b; }
  return s;
}
static std::string cut(const char *src, size_t limit) {
  char out[128];
  return std::string(out, copyUtf8(src, out, limit));
}
static bool parse(std::initializer_list<uint8_t> bytes, Command *c) {
  uint8_t b[4] = {};
  size_t n = 0;
  for (uint8_t v : bytes) b[n++] = v;
  return parseCommand(b, n, c);
}
static std::string title(const NowPlaying &n) { return std::string(n.title, n.titleLen); }
static std::string artist(const NowPlaying &n) { return std::string(n.artist, n.artistLen); }

static void vectors() {
  uint8_t b[NOW_MAX_LEN];
  State off = { 0x1F, SLEEP_OFF, 0, 0 };
  encodeState(off, b);
  CHECK(hex(b, STATE_LEN) == "01 1F 00 00 00 00 00 00 00 00 00", "NV1 (tenth byte: SPEC-V3 VA12)");
  State run = { 0x1F, SLEEP_RUNNING, 1800, 30 };
  encodeState(run, b);
  CHECK(hex(b, STATE_LEN) == "01 1F 00 00 00 01 08 07 1E 00 00", "NV2");
  NowPlaying n = {};
  CHECK(hex(b, encodeNowPlaying(n, b)) == "01 00 00 00 00 00 00 00", "NV4");
  n.durationMs = 252000;
  n.titleLen = (uint8_t)copyUtf8("D\xC3\xA9j\xC3\xA0 Vu", n.title, TITLE_MAX);
  n.artistLen = (uint8_t)copyUtf8("CSNY", n.artist, ARTIST_MAX);
  CHECK(hex(b, encodeNowPlaying(n, b)) ==
        "01 60 D8 03 00 09 04 00 44 C3 A9 6A C3 A0 20 56 75 43 53 4E 59", "NV5");
  ledfx::Rgb f[ledfx::NUM_LEDS];
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) { f[i].r = i; f[i].g = 2 * i; f[i].b = 3 * i; }
  encodeFrame(f, b);
  CHECK(hex(b, FRAME_LEN) ==
        "08 00 00 00 01 02 03 02 04 06 03 06 09 04 08 0C 05 0A 0F 06 0C 12 07 0E 15", "NV6");
  CHECK(NOW_MAX_LEN == 180 && FRAME_LEN == 25, "sizes");
}

static void text() {
  CHECK(cut("abcd\xC3\xA9", 5) == "abcd", "NV8 cut before a split code point");
  CHECK(cut("abc\xC3\xA9", 5) == "abc\xC3\xA9", "NV8 exact fit");
  CHECK(cut("a\xFF" "b", 9) == "a?b", "NV8 bad byte");
  CHECK(cut("a\nb", 9) == "a b" && cut("a\x7F", 9) == "a ", "NV8 control");
  CHECK(cut("\xE2\x82", 9) == "??", "NV8 cut-off sequence");
  CHECK(cut("\xED\xA0\x80", 9) == "???", "NV8 surrogate");
  CHECK(cut("\xC0\xAF", 9) == "??", "NV8 overlong");
  CHECK(cut("ab\xF0\x9F\x8E\xB5", 5) == "ab", "NV8 emoji cut");
  CHECK(cut("ab\xF0\x9F\x8E\xB5", 6) == "ab\xF0\x9F\x8E\xB5", "NV8 emoji fits");
  CHECK(cut("\xF4\x90\x80\x80", 9) == "????", "above U+10FFFF");
  CHECK(cut("", 5) == "" && cut("abc", 0) == "", "empty");
}

static void commands() {
  Command c = { 0, 0 };
  CHECK(parse({0x01}, &c) && c.op == 1 && parse({0x02}, &c) && c.op == 2, "old commands");
  CHECK(!parse({0x01, 0}, &c) && !parse({0x20, 0}, &c) && !parse({0x24}, &c) && !parse({0x24, 1, 1}, &c), "exact length");
  CHECK(!parse({}, &c) && !parse({0x03}, &c) && !parse({0x28}, &c) && !parseCommand(NULL, 1, &c), "unknown");
  CHECK(parse({0x24, 64}, &c) && c.arg == 64 && parse({0x24, 200}, &c) && c.arg == 127, "volume clamps");
  CHECK(!parse({0x25, 0}, &c) && parse({0x25, 255}, &c) && c.arg == 240, "sleep range");

  CommandQueue q;
  Command vol = { OP_SET_VOLUME, 10 }, next = { OP_NEXT, 0 }, mute = { OP_MUTE_TOGGLE, 0 };
  uint32_t t = 0xFFFFFFF0u;  // across the wrap
  CHECK(!q.pop(t, &c), "empty");
  for (int i = 0; i < 50; ++i) { vol.arg = (uint8_t)i; CHECK(q.push(vol), "drag"); }
  CHECK(q.pop(t, &c) && c.arg == 49 && !q.pop(t, &c), "a drag keeps one entry, the last");
  q.push(vol); q.push(mute); vol.arg = 7; q.push(vol);
  CHECK(!q.pop(t + 99, &c) && q.pop(t + 100, &c) && c.arg == 49, "volume gap");
  CHECK(q.pop(t + 200, &c) && c.op == OP_MUTE_TOGGLE, "order kept around mute");
  CHECK(!q.pop(t + 299, &c) && q.pop(t + 300, &c) && c.arg == 7, "mute counts as volume");
  q.push(next); q.push(next); q.push(vol);
  CHECK(q.pop(t + 400, &c) && !q.pop(t + 699, &c), "transport gap holds the line");
  CHECK(q.pop(t + 700, &c) && c.op == OP_NEXT && q.pop(t + 700, &c) && c.op == OP_SET_VOLUME, "then both");
  for (int i = 0; i < COMMAND_QUEUE_LEN; ++i) CHECK(q.push(next), "fill");
  CHECK(!q.push(mute), "full drops the new one");
}

static void metadata() {
  MetadataCollector m;
  NowPlaying n = {};
  uint32_t t = 0xFFFFFFC0u;
  CHECK(!m.take(t, &n), "nothing at the start");
  m.attribute(ATTR_TITLE, "One", t);
  m.attribute(ATTR_ARTIST, "A", t + 1);
  m.attribute(ATTR_ALBUM, "B", t + 2);
  CHECK(!m.take(t + 3, &n), "not finished");
  m.attribute(ATTR_PLAYING_TIME, "4294967295", t + 4);
  CHECK(m.take(t + 4, &n) && title(n) == "One" && n.durationMs == 0xFFFFFFFFu, "all four finish it");
  CHECK(!m.take(t + 999, &n), "once");
  m.attribute(ATTR_TITLE, "Two", t + 1000);
  CHECK(!m.take(t + 1199, &n) && m.take(t + 1200, &n), "settles");
  CHECK(title(n) == "Two" && n.artistLen == 0 && n.albumLen == 0 && n.durationMs == 0, "nothing left over");
  m.attribute(ATTR_TITLE, "Three", t + 2000);
  m.attribute(ATTR_ARTIST, "C", t + 2001);
  m.attribute(ATTR_TITLE, "Four", t + 2002);
  CHECK(m.take(t + 2003, &n) && title(n) == "Three" && artist(n) == "C", "a repeat finishes the one before");
  CHECK(m.take(t + 2202, &n) && title(n) == "Four" && n.artistLen == 0, "and starts a new one");
  bool published = false;
  for (uint32_t i = 0; i < 20; ++i) {
    m.attribute(ATTR_TITLE, "Again", t + 3000 + i * 50);
    published = m.take(t + 3000 + i * 50, &n) || published;
  }
  CHECK(published, "repeats do not block publishing");
  m.attribute(ATTR_TITLE, "Gone", t + 9000);
  m.clear();
  CHECK(m.take(t + 9001, &n) && n.titleLen == 0 && !m.take(t + 9999, &n), "clear drops the staged batch");
  const char *bad[] = { "", "12a", "-1", "4294967296", "99999999999999" };
  for (int i = 0; i < 5; ++i) {
    m.attribute(ATTR_PLAYING_TIME, bad[i], t + 20000 + 1000 * i);
    CHECK(m.take(t + 20500 + 1000 * i, &n) && n.durationMs == 0, "bad playing time");
  }
  m.attribute(0x08, "3", t + 30000);
  CHECK(!m.take(t + 31000, &n), "other attributes ignored");
}

static void frames() {
  FrameScheduler s;
  uint8_t a[FRAME_LEN] = { 8, 1 }, b[FRAME_LEN] = { 8, 2 };
  uint32_t t = 0xFFFFFF00u;
  CHECK(s.pick(t, 0, a) == -1, "no subscriber, no frame");
  CHECK(s.pick(t, 1, a) == 0 && s.pick(t + 99, 1, b) == -1 && s.pick(t + 100, 1, b) == 0, "10 a second");
  CHECK(s.pick(t + 200, 1, b) == -1 && s.pick(t + 1099, 1, b) == -1 && s.pick(t + 1100, 1, b) == 0, "refresh");
  s.reset(0);
  CHECK(s.pick(t + 1200, 1, b) == 0, "reset is due at once");
  int sent[MAX_LINKS] = {};
  for (uint32_t i = 0; i < 1000; i += 20) {
    a[2] = (uint8_t)(i / 20);
    int k = s.pick(t + 5000 + i, 0x5, a);
    if (k >= 0) ++sent[k];
  }
  CHECK(sent[0] == 5 && sent[2] == 5 && sent[1] == 0, "two links share the rate");
  FrameScheduler u;
  CHECK(u.pick(t, 3, b) == 0 && u.pick(t + 100, 3, b) == 1 && u.pick(t + 200, 3, b) == -1, "same frame reaches both");
}

static void sleep() {
  SleepTimer s;
  uint32_t t = 0xFFFFF000u;
  CHECK(s.state() == SLEEP_OFF && s.scale(t) == 255 && !s.tick(t, true), "off");
  s.start(1, t);
  CHECK(s.secondsLeft(t) == 60 && s.secondsLeft(t + 1) == 60 && s.secondsLeft(t + 59001) == 1, "seconds");
  s.wake();
  CHECK(s.state() == SLEEP_RUNNING && s.minutesSet() == 1, "a touch does not stop a running timer");
  CHECK(!s.tick(t + 59999, true) && s.scale(t + 59999) == 255, "not yet");
  CHECK(s.tick(t + 60000, true) && s.state() == SLEEP_FADING, "pause at the end");
  uint32_t f = t + 60000;
  CHECK(s.scale(f) == 255 && s.scale(f + 2500) == 127 && s.scale(f + 5000) == 0 && s.secondsLeft(f) == 0, "fade");
  CHECK(!s.tick(f + 100, true) && !s.tick(f + 500, false) && !s.tick(f + 5000, false), "one pause is enough");
  CHECK(s.state() == SLEEP_ASLEEP && s.scale(f + 9000000) == 0 && s.minutesSet() == 1, "asleep");
  CHECK(!s.tick(f + 6000, true) && s.state() == SLEEP_OFF && s.scale(f + 6000) == 255, "music again wakes");
  s.start(1, t);
  s.tick(t + 60000, true);
  CHECK(!s.tick(f + 4999, true) && s.tick(f + 5000, true), "an ignored pause is sent once more");
  CHECK(!s.tick(f + 5001, true) && s.state() == SLEEP_ASLEEP, "and it stays dark");
  s.wake();
  CHECK(s.state() == SLEEP_OFF && s.minutesSet() == 0, "wake");
  s.start(1, t);
  CHECK(!s.tick(t + 60000, false) && s.state() == SLEEP_FADING, "nothing to pause");
  s.start(2, f);
  CHECK(s.state() == SLEEP_RUNNING && s.secondsLeft(f) == 120 && s.starts() == 4, "restart");
  s.cancel();
  CHECK(s.state() == SLEEP_OFF, "cancel");
  s.start(255, t);
  CHECK(s.secondsLeft(t) == 14400 && s.minutesSet() == 240, "longest");
  s.start(0, t);
  CHECK(s.minutesSet() == 240, "0 is ignored");
}

static std::string line(const KeyTrace &k) {
  char out[KEY_LINE_MAX];
  k.line(out);
  return out;
}

static void keyTrace() {  // NA20
  const uint32_t t = 0xFFFFFFF0u;  // millis() wraps on the way
  KeyTrace k;
  CHECK(!k.active() && !k.finished(t), "nothing yet");
  k.answer(KEY_PAUSE, false, 9, t);
  CHECK(!k.active(), "an answer to nothing");

  k.begin(KEY_PAUSE, true, 0x25B);
  k.sending(false, t);
  k.result(false, 0);
  k.answer(KEY_NEXT, false, 9, t + 5);     // of an older command
  k.answer(KEY_PAUSE, true, 9, t + 5);     // the release is not sent yet
  k.answer(KEY_PAUSE, false, 9, t + 12);
  k.answer(KEY_PAUSE, false, 10, t + 50);  // the first one counts
  CHECK(!k.finished(t + 5000), "the release is still to come");
  k.sending(true, t + 100);
  k.answer(KEY_PAUSE, true, 9, t + 109);   // can come before the call returns
  k.result(true, 0);
  CHECK(!k.finished(t + 109), "not ended");
  k.end();
  CHECK(k.finished(t + 109), "both answered");
  CHECK(line(k) == "[avrc] pause 0x46, channel up, phone features 0x25b; press queued, accepted (9) after 12 ms; "
                   "release queued, accepted (9) after 9 ms", "accepted");
  k.clear();
  CHECK(!k.active() && !k.finished(t + 5000), "printed once");

  k.begin(KEY_NEXT, false, 0);
  k.sending(false, t);
  k.result(false, 0);
  k.sending(true, t + 100);
  k.result(true, 0);
  k.end();
  CHECK(!k.finished(t + 1099) && k.finished(t + 1100), "waits 1000 ms after the last part");
  CHECK(line(k) == "[avrc] next 0x4b, channel down, phone features 0x000; press queued, no answer; "
                   "release queued, no answer", "no answer");

  k.begin(KEY_PLAY, true, 1);
  k.sending(false, t);
  k.result(false, 259);
  k.end();
  CHECK(k.finished(t), "a failed press is not waited for");
  CHECK(line(k) == "[avrc] play 0x44, channel up, phone features 0x001; press failed: 259; release not sent", "failed");

  k.begin(KEY_PREVIOUS, false, 0xFFFFFFFFu);
  for (int i = 0; i < 2; ++i) {
    k.sending(i == 1, t);
    k.answer(KEY_PREVIOUS, i == 1, 8, t - 1);
  }
  const std::string longest = line(k);
  const std::string tail = "release queued, not implemented (8) after 4294967295 ms";
  CHECK(longest.size() < (size_t)KEY_LINE_MAX - 4 && longest.substr(longest.size() - tail.size()) == tail, "the longest fits");
}

int main() {
  vectors();
  text();
  commands();
  metadata();
  frames();
  sleep();
  keyTrace();
  printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
