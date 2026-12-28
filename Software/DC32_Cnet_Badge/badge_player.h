#pragma once
// Player link (SPEC-PLAYER.md): commands, now-playing text, LED frames and the sleep timer.
// Pure C++, tested on a computer. Nothing here locks; player_service does.
#include <stdint.h>
#include <stddef.h>
#include "led_fx.h"

namespace player {

// N2, N3
const int STATE_LEN = 11;
const uint32_t CAP_TRANSPORT = 1u << 0;
const uint32_t CAP_VOLUME = 1u << 1;
const uint32_t CAP_NOW_PLAYING = 1u << 2;
const uint32_t CAP_LED_FRAMES = 1u << 3;
const uint32_t CAP_SLEEP_TIMER = 1u << 4;
const uint32_t CAP_PALETTE = 1u << 5;     // SPEC-V3 V8
const uint32_t CAP_BEAT_FLASH = 1u << 6;
const uint32_t CAP_DIM_IDLE = 1u << 7;
const uint32_t CAP_AUDIO_LINK = 1u << 8;  // SPEC-PAIR K9: one-step audio pairing
const uint32_t CAP_AUDIO_PAGE = 1u << 9;
const uint32_t CAP_PAD_MAP = 1u << 10;    // SPEC-PADS PS4
const uint32_t CAP_PAIRING = CAP_AUDIO_LINK | CAP_AUDIO_PAGE;  // left out when the SDK is not the pinned one (K4)
const uint32_t CAPABILITIES = CAP_TRANSPORT | CAP_VOLUME | CAP_NOW_PLAYING | CAP_LED_FRAMES | CAP_SLEEP_TIMER |
  CAP_PALETTE | CAP_BEAT_FLASH | CAP_DIM_IDLE | CAP_PAIRING | CAP_PAD_MAP;

enum SleepState { SLEEP_OFF = 0, SLEEP_RUNNING, SLEEP_FADING, SLEEP_ASLEEP };

struct State {
  uint32_t caps;
  uint8_t sleepState;
  uint16_t secondsLeft;
  uint8_t minutesSet;
  bool lightsOff;       // SPEC-V3 VA12: the idle dimming has the lights off
  bool switchedOff;     // SPEC-PADS PS5: a pad has switched them off
  uint8_t padChanges;   // PS5: settings changed with a pad since the start
};
void encodeState(const State &s, uint8_t out[STATE_LEN]);

// N4. 0x01 and 0x02 are badge::Command values.
enum Op {
  OP_RESET_SETTINGS = 0x01,
  OP_FORGET_BONDS = 0x02,
  OP_PLAY_PAUSE = 0x20,
  OP_NEXT = 0x21,
  OP_PREVIOUS = 0x22,
  OP_MUTE_TOGGLE = 0x23,
  OP_SET_VOLUME = 0x24,
  OP_SLEEP_START = 0x25,
  OP_SLEEP_CANCEL = 0x26,
  OP_AUDIO_PAGE = 0x27     // SPEC-PAIR K10
};
const uint8_t MAX_SLEEP_MINUTES = 240;
struct Command { uint8_t op; uint8_t arg; uint16_t connId; };  // connId: who wrote it; set by player_service
bool parseCommand(const uint8_t *data, size_t len, Command *out);  // false: ignore the write

// N8, N9
const int COMMAND_QUEUE_LEN = 8;
const uint32_t TRANSPORT_GAP_MS = 300;
const uint32_t VOLUME_GAP_MS = 100;
class CommandQueue {
public:
  CommandQueue();
  bool push(const Command &c);                 // false when full
  bool pop(uint32_t nowMs, Command *out);      // false when empty or the next command must wait
private:
  Command items_[COMMAND_QUEUE_LEN];
  int head_, count_;
  bool transportRan_, volumeRan_;
  uint32_t transportAt_, volumeAt_;
};

// N5, N6
const int TITLE_MAX = 72;
const int ARTIST_MAX = 52;
const int ALBUM_MAX = 48;
const int NOW_HEADER_LEN = 8;
const int NOW_MAX_LEN = NOW_HEADER_LEN + TITLE_MAX + ARTIST_MAX + ALBUM_MAX;
struct NowPlaying {
  uint32_t durationMs;
  uint8_t titleLen, artistLen, albumLen;
  char title[TITLE_MAX], artist[ARTIST_MAX], album[ALBUM_MAX];
};
size_t copyUtf8(const char *src, char *dst, size_t limit);  // returns the bytes written; no terminator
size_t encodeNowPlaying(const NowPlaying &n, uint8_t out[NOW_MAX_LEN]);

// N11, NA4. Attribute ids are AVRCP's (esp_avrc_md_attr_mask_t).
const uint8_t ATTR_TITLE = 0x01;
const uint8_t ATTR_ARTIST = 0x02;
const uint8_t ATTR_ALBUM = 0x04;
const uint8_t ATTR_PLAYING_TIME = 0x40;
const uint8_t ATTR_ALL = ATTR_TITLE | ATTR_ARTIST | ATTR_ALBUM | ATTR_PLAYING_TIME;
const uint32_t METADATA_SETTLE_MS = 200;
class MetadataCollector {
public:
  MetadataCollector();
  void attribute(uint8_t id, const char *text, uint32_t nowMs);
  void clear();                                // the source went away (N12, NA5)
  bool take(uint32_t nowMs, NowPlaying *out);  // true when a finished batch is ready
private:
  void finish();
  NowPlaying staging_, done_;
  uint8_t seen_;
  bool ready_;
  uint32_t lastAt_;
};

// N7, N13, NA6
const int FRAME_LEN = 1 + 3 * ledfx::NUM_LEDS;
const uint32_t FRAME_INTERVAL_MS = 100;   // one frame notification per this long, for the whole badge
const uint32_t FRAME_REFRESH_MS = 1000;   // an unchanged frame is repeated this often
const int MAX_LINKS = 4;
void encodeFrame(const ledfx::Rgb frame[ledfx::NUM_LEDS], uint8_t out[FRAME_LEN]);
class FrameScheduler {
public:
  FrameScheduler();
  void reset(int link);  // a new subscriber, or a send that failed: it is due a frame
  // The link to send `frame` to now, or -1. eligible: bit i = link i may get frames.
  int pick(uint32_t nowMs, uint32_t eligible, const uint8_t frame[FRAME_LEN]);
private:
  struct PerLink { bool sent; uint32_t at; uint8_t last[FRAME_LEN]; };
  PerLink links_[MAX_LINKS];
  int next_;
  bool ran_;
  uint32_t slotAt_;
};

// N14..N16, NA7
const uint32_t SLEEP_FADE_MS = 5000;
class SleepTimer {
public:
  SleepTimer();
  void start(uint8_t minutes, uint32_t nowMs);
  void cancel();
  void wake();                                 // fading or asleep -> off; a running timer goes on
  bool tick(uint32_t nowMs, bool playing);     // true: send pause now
  SleepState state() const { return state_; }
  uint16_t secondsLeft(uint32_t nowMs) const;
  uint8_t minutesSet() const { return state_ == SLEEP_OFF ? 0 : minutes_; }
  uint8_t scale(uint32_t nowMs) const;         // LED output scale, 255 = unchanged
  uint32_t starts() const { return starts_; }  // counts start() calls, so a restart is seen (N17)
private:
  SleepState state_;
  uint8_t minutes_;
  bool sawStopped_;
  uint32_t since_;
  uint32_t starts_;
};

// AVRCP pass-through keys (esp_avrc_pt_cmd_t)
const uint8_t KEY_PLAY = 0x44;
const uint8_t KEY_PAUSE = 0x46;
const uint8_t KEY_NEXT = 0x4B;
const uint8_t KEY_PREVIOUS = 0x4C;

// NA20: one play, pause, next or previous on its way to the phone, for the log
const uint32_t KEY_ANSWER_WAIT_MS = 1000;
const int KEY_LINE_MAX = 240;
class KeyTrace {
public:
  KeyTrace();
  // `channel`: the library says AVRCP is up. `features`: the phone's, 0 = not told.
  void begin(uint8_t key, bool channel, uint32_t features);
  void sending(bool release, uint32_t nowMs);  // before the call: the answer can come before it returns
  void result(bool release, int err);          // what the call returned, 0 = ok
  void answer(uint8_t key, bool release, uint8_t code, uint32_t nowMs);  // the phone's response
  void end();                                  // nothing more will be sent
  bool active() const { return active_; }
  bool finished(uint32_t nowMs) const;         // ended, and every part is answered, failed or too late
  void line(char out[KEY_LINE_MAX]) const;
  void clear() { active_ = false; }
private:
  struct Part { bool sent, answered; int err; uint8_t code; uint32_t sentAt, answeredAt; };
  Part part_[2];  // press, release
  bool active_, ended_, channel_;
  uint8_t key_;
  uint32_t features_;
};

}  // namespace player
