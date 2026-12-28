#include "badge_player.h"
#include <stdio.h>
#include <string.h>

namespace player {

namespace {

void putU32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

// Length of the valid UTF-8 code point at s (NUL-terminated), or 0
size_t codePointLen(const uint8_t *s) {
  uint8_t b = s[0];
  if (b < 0x80) return 1;
  size_t n;
  uint8_t lo = 0x80, hi = 0xBF;  // allowed range of the second byte
  if (b >= 0xC2 && b <= 0xDF) n = 2;
  else if (b >= 0xE0 && b <= 0xEF) {
    n = 3;
    if (b == 0xE0) lo = 0xA0;  // overlong
    if (b == 0xED) hi = 0x9F;  // surrogates
  } else if (b >= 0xF0 && b <= 0xF4) {
    n = 4;
    if (b == 0xF0) lo = 0x90;  // overlong
    if (b == 0xF4) hi = 0x8F;  // above U+10FFFF
  } else return 0;
  if (s[1] < lo || s[1] > hi) return 0;  // also stops at the NUL
  for (size_t i = 2; i < n; ++i) {
    if (s[i] < 0x80 || s[i] > 0xBF) return 0;
  }
  return n;
}

uint32_t parseMs(const char *text) {
  if (*text == '\0') return 0;
  uint32_t v = 0;
  for (; *text; ++text) {
    if (*text < '0' || *text > '9') return 0;
    uint32_t d = (uint32_t)(*text - '0');
    if (v > (0xFFFFFFFFu - d) / 10u) return 0;
    v = v * 10u + d;
  }
  return v;
}

bool isTransport(uint8_t op) { return op == OP_PLAY_PAUSE || op == OP_NEXT || op == OP_PREVIOUS; }
bool isVolume(uint8_t op) { return op == OP_MUTE_TOGGLE || op == OP_SET_VOLUME; }

}  // namespace

void encodeState(const State &s, uint8_t out[STATE_LEN]) {
  out[0] = 1;
  putU32(out + 1, s.caps);
  out[5] = s.sleepState;
  out[6] = (uint8_t)s.secondsLeft;
  out[7] = (uint8_t)(s.secondsLeft >> 8);
  out[8] = s.minutesSet;
  out[9] = (uint8_t)((s.lightsOff ? 1 : 0) | (s.switchedOff ? 2 : 0));
  out[10] = s.padChanges;
}

bool parseCommand(const uint8_t *data, size_t len, Command *out) {
  if (data == NULL || len == 0) return false;
  Command c = { data[0], 0, 0 };
  switch (data[0]) {
    case OP_RESET_SETTINGS:
    case OP_FORGET_BONDS:
    case OP_PLAY_PAUSE:
    case OP_NEXT:
    case OP_PREVIOUS:
    case OP_MUTE_TOGGLE:
    case OP_SLEEP_CANCEL:
    case OP_AUDIO_PAGE:
      if (len != 1) return false;
      break;
    case OP_SET_VOLUME:
      if (len != 2) return false;
      c.arg = data[1] > 127 ? 127 : data[1];
      break;
    case OP_SLEEP_START:
      if (len != 2 || data[1] == 0) return false;
      c.arg = data[1] > MAX_SLEEP_MINUTES ? MAX_SLEEP_MINUTES : data[1];
      break;
    default:
      return false;
  }
  *out = c;
  return true;
}

CommandQueue::CommandQueue()
    : head_(0), count_(0), transportRan_(false), volumeRan_(false), transportAt_(0), volumeAt_(0) {}

bool CommandQueue::push(const Command &c) {
  if (count_ > 0 && c.op == OP_SET_VOLUME) {
    Command &newest = items_[(head_ + count_ - 1) % COMMAND_QUEUE_LEN];
    if (newest.op == OP_SET_VOLUME) {
      newest = c;
      return true;
    }
  }
  if (count_ == COMMAND_QUEUE_LEN) return false;
  items_[(head_ + count_) % COMMAND_QUEUE_LEN] = c;
  ++count_;
  return true;
}

bool CommandQueue::pop(uint32_t nowMs, Command *out) {
  if (count_ == 0) return false;
  Command c = items_[head_];
  if (isTransport(c.op)) {
    if (transportRan_ && (uint32_t)(nowMs - transportAt_) < TRANSPORT_GAP_MS) return false;
    transportRan_ = true;
    transportAt_ = nowMs;
  } else if (isVolume(c.op)) {
    if (volumeRan_ && (uint32_t)(nowMs - volumeAt_) < VOLUME_GAP_MS) return false;
    volumeRan_ = true;
    volumeAt_ = nowMs;
  }
  head_ = (head_ + 1) % COMMAND_QUEUE_LEN;
  --count_;
  *out = c;
  return true;
}

size_t copyUtf8(const char *src, char *dst, size_t limit) {
  const uint8_t *s = (const uint8_t *)src;
  size_t n = 0;
  while (*s && n < limit) {
    size_t len = codePointLen(s);
    if (len <= 1) {
      dst[n++] = len == 0 ? '?' : (*s < 0x20 || *s == 0x7F) ? ' ' : (char)*s;
      ++s;
      continue;
    }
    if (n + len > limit) break;
    memcpy(dst + n, s, len);
    n += len;
    s += len;
  }
  return n;
}

size_t encodeNowPlaying(const NowPlaying &n, uint8_t out[NOW_MAX_LEN]) {
  out[0] = 1;
  putU32(out + 1, n.durationMs);
  out[5] = n.titleLen;
  out[6] = n.artistLen;
  out[7] = n.albumLen;
  size_t at = NOW_HEADER_LEN;
  memcpy(out + at, n.title, n.titleLen);
  at += n.titleLen;
  memcpy(out + at, n.artist, n.artistLen);
  at += n.artistLen;
  memcpy(out + at, n.album, n.albumLen);
  return at + n.albumLen;
}

MetadataCollector::MetadataCollector() : seen_(0), ready_(false), lastAt_(0) {
  memset(&staging_, 0, sizeof(staging_));
  memset(&done_, 0, sizeof(done_));
}

void MetadataCollector::finish() {
  done_ = staging_;
  ready_ = true;
  seen_ = 0;
}

void MetadataCollector::attribute(uint8_t id, const char *text, uint32_t nowMs) {
  if ((id & ATTR_ALL) == 0 || (id & (id - 1)) != 0) return;
  if (text == NULL) text = "";
  // A repeat, or a gap that loop() has not looked at yet, ends the batch before this one
  if (seen_ != 0 && ((seen_ & id) || (uint32_t)(nowMs - lastAt_) >= METADATA_SETTLE_MS)) finish();
  if (seen_ == 0) memset(&staging_, 0, sizeof(staging_));
  seen_ |= id;
  lastAt_ = nowMs;
  switch (id) {
    case ATTR_TITLE: staging_.titleLen = (uint8_t)copyUtf8(text, staging_.title, TITLE_MAX); break;
    case ATTR_ARTIST: staging_.artistLen = (uint8_t)copyUtf8(text, staging_.artist, ARTIST_MAX); break;
    case ATTR_ALBUM: staging_.albumLen = (uint8_t)copyUtf8(text, staging_.album, ALBUM_MAX); break;
    default: staging_.durationMs = parseMs(text); break;
  }
  if (seen_ == ATTR_ALL) finish();
}

void MetadataCollector::clear() {
  seen_ = 0;
  memset(&done_, 0, sizeof(done_));
  ready_ = true;
}

bool MetadataCollector::take(uint32_t nowMs, NowPlaying *out) {
  if (seen_ != 0 && (uint32_t)(nowMs - lastAt_) >= METADATA_SETTLE_MS) finish();
  if (!ready_) return false;
  ready_ = false;
  *out = done_;
  return true;
}

void encodeFrame(const ledfx::Rgb frame[ledfx::NUM_LEDS], uint8_t out[FRAME_LEN]) {
  out[0] = (uint8_t)ledfx::NUM_LEDS;
  for (int i = 0; i < ledfx::NUM_LEDS; ++i) {
    out[1 + 3 * i] = frame[i].r;
    out[2 + 3 * i] = frame[i].g;
    out[3 + 3 * i] = frame[i].b;
  }
}

FrameScheduler::FrameScheduler() : next_(0), ran_(false), slotAt_(0) { memset(links_, 0, sizeof(links_)); }

void FrameScheduler::reset(int link) { links_[link].sent = false; }

int FrameScheduler::pick(uint32_t nowMs, uint32_t eligible, const uint8_t frame[FRAME_LEN]) {
  if (eligible == 0) return -1;
  if (ran_ && (uint32_t)(nowMs - slotAt_) < FRAME_INTERVAL_MS) return -1;
  for (int k = 0; k < MAX_LINKS; ++k) {
    int i = (next_ + k) % MAX_LINKS;
    if (!(eligible & (1u << i))) continue;
    PerLink &l = links_[i];
    if (l.sent && (uint32_t)(nowMs - l.at) < FRAME_REFRESH_MS && memcmp(l.last, frame, FRAME_LEN) == 0) continue;
    l.sent = true;
    l.at = nowMs;
    memcpy(l.last, frame, FRAME_LEN);
    next_ = (i + 1) % MAX_LINKS;
    ran_ = true;
    slotAt_ = nowMs;
    return i;
  }
  return -1;
}

SleepTimer::SleepTimer() : state_(SLEEP_OFF), minutes_(0), sawStopped_(false), since_(0), starts_(0) {}

void SleepTimer::start(uint8_t minutes, uint32_t nowMs) {
  if (minutes == 0) return;
  minutes_ = minutes > MAX_SLEEP_MINUTES ? MAX_SLEEP_MINUTES : minutes;
  state_ = SLEEP_RUNNING;
  since_ = nowMs;
  ++starts_;
}

void SleepTimer::cancel() { state_ = SLEEP_OFF; }

void SleepTimer::wake() {
  if (state_ != SLEEP_RUNNING) state_ = SLEEP_OFF;
}

bool SleepTimer::tick(uint32_t nowMs, bool playing) {
  if (state_ == SLEEP_OFF) return false;
  if (state_ == SLEEP_RUNNING) {
    if ((uint32_t)(nowMs - since_) < (uint32_t)minutes_ * 60000u) return false;
    state_ = SLEEP_FADING;
    since_ = nowMs;
    sawStopped_ = !playing;
    return playing;
  }
  if (!playing) sawStopped_ = true;
  else if (sawStopped_) {
    state_ = SLEEP_OFF;  // someone started the music again (N15)
    return false;
  }
  if (state_ == SLEEP_FADING && (uint32_t)(nowMs - since_) >= SLEEP_FADE_MS) {
    state_ = SLEEP_ASLEEP;
    return playing;  // the first pause was ignored: ask once more (NA7)
  }
  return false;
}

uint16_t SleepTimer::secondsLeft(uint32_t nowMs) const {
  if (state_ != SLEEP_RUNNING) return 0;
  uint32_t total = (uint32_t)minutes_ * 60000u;
  uint32_t elapsed = (uint32_t)(nowMs - since_);
  if (elapsed >= total) return 0;
  return (uint16_t)((total - elapsed + 999u) / 1000u);
}

uint8_t SleepTimer::scale(uint32_t nowMs) const {
  if (state_ == SLEEP_ASLEEP) return 0;
  if (state_ != SLEEP_FADING) return 255;
  uint32_t elapsed = (uint32_t)(nowMs - since_);
  if (elapsed >= SLEEP_FADE_MS) return 0;
  return (uint8_t)(255u * (SLEEP_FADE_MS - elapsed) / SLEEP_FADE_MS);
}

// --- Key trace (NA20) ---------------------------------------------------------------------------------------

KeyTrace::KeyTrace() : part_(), active_(false), ended_(false), channel_(false), key_(0), features_(0) {}

void KeyTrace::begin(uint8_t key, bool channel, uint32_t features) {
  *this = KeyTrace();
  active_ = true;
  key_ = key;
  channel_ = channel;
  features_ = features;
}

void KeyTrace::sending(bool release, uint32_t nowMs) {
  part_[release].sent = true;
  part_[release].sentAt = nowMs;
}

void KeyTrace::result(bool release, int err) { part_[release].err = err; }

void KeyTrace::answer(uint8_t key, bool release, uint8_t code, uint32_t nowMs) {
  Part &p = part_[release];
  if (!active_ || key != key_ || !p.sent || p.answered) return;
  p.answered = true;
  p.code = code;
  p.answeredAt = nowMs;
}

void KeyTrace::end() { ended_ = true; }

bool KeyTrace::finished(uint32_t nowMs) const {
  if (!active_ || !ended_) return false;
  for (const Part &p : part_) {
    if (p.sent && p.err == 0 && !p.answered && (uint32_t)(nowMs - p.sentAt) < KEY_ANSWER_WAIT_MS) return false;
  }
  return true;
}

void KeyTrace::line(char out[KEY_LINE_MAX]) const {
  const char *name = key_ == KEY_PLAY ? "play" : key_ == KEY_PAUSE ? "pause" : key_ == KEY_NEXT ? "next"
                   : key_ == KEY_PREVIOUS ? "previous" : "key";
  int n = snprintf(out, KEY_LINE_MAX, "[avrc] %s 0x%02x, channel %s, phone features 0x%03x", name, key_,
                   channel_ ? "up" : "down", (unsigned)features_);
  for (int i = 0; i < 2; ++i) {
    const Part &p = part_[i];
    const char *what = i == 0 ? "press" : "release";
    if (!p.sent) {
      n += snprintf(out + n, KEY_LINE_MAX - n, "; %s not sent", what);
    } else if (p.err != 0) {
      n += snprintf(out + n, KEY_LINE_MAX - n, "; %s failed: %d", what, p.err);
    } else if (!p.answered) {
      n += snprintf(out + n, KEY_LINE_MAX - n, "; %s queued, no answer", what);
    } else {
      const char *code = p.code == 8 ? "not implemented" : p.code == 9 ? "accepted" : p.code == 10 ? "rejected" : "code";
      n += snprintf(out + n, KEY_LINE_MAX - n, "; %s queued, %s (%u) after %u ms", what, code, p.code,
                    (unsigned)(p.answeredAt - p.sentAt));
    }
  }
}

}  // namespace player
