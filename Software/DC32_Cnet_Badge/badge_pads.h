#pragma once
// What the touch pads do (SPEC-PADS.md): the actions, the map from pads to actions, and the dispatcher that turns
// presses into actions. Pure C++, tested on a computer.
#include <stdint.h>

namespace pads {

// PM1, in board order
enum Pad { PLAY = 0, RWD, FWD, VDN, VUP, MUTE, COUNT };

// PM1. The numbers are stored and sent: append only.
enum Action {
  ACT_NONE = 0x00,
  ACT_PLAY_PAUSE = 0x01,
  ACT_NEXT_TRACK = 0x02,
  ACT_PREV_TRACK = 0x03,
  ACT_VOLUME_UP = 0x04,
  ACT_VOLUME_DOWN = 0x05,
  ACT_MUTE = 0x06,
  ACT_NEXT_MODE = 0x07,
  ACT_PREV_MODE = 0x08,
  ACT_NEXT_IDLE = 0x09,
  ACT_PREV_IDLE = 0x0A,
  ACT_NEXT_LOOK = 0x0B,
  ACT_PREV_LOOK = 0x0C,
  ACT_BRIGHTER = 0x0D,
  ACT_DARKER = 0x0E,
  ACT_LIGHTS = 0x0F,
  ACT_SLEEP = 0x10,
  ACT_COUNT,
  ACT_PAIR = 0xFF           // only as Play's hold (PM5)
};

const uint32_t REPEAT_DELAY_MS = 600;  // PM3: first repeat after...
const uint32_t REPEAT_MS = 250;        // ...then this often
const uint32_t HOLD_MS = 800;          // PM7
const uint32_t PAIR_HOLD_MS = 3000;
const uint8_t BRIGHTNESS_STEP = 25;    // PM1
const uint8_t SLEEP_MINUTES = 30;      // PM10

struct PadActions { uint8_t tap, hold; };
struct Map { PadActions pad[COUNT]; };

Map defaultMap();                                 // PM2
bool equal(const Map &a, const Map &b);
bool repeats(uint8_t action);                     // PM3
// PM6: `m` made to follow the rules. `base` must follow them already; its actions replace the ones that cannot be.
Map correct(const Map &m, const Map &base);

// PM1: one step brighter or darker, within the limits of the setting
uint8_t stepBrightness(uint8_t brightness, bool up);

// Turns the debounced presses into actions (PM7, PM8). At most one action for each call; ACT_NONE: nothing to do.
class Dispatcher {
public:
  Dispatcher();
  uint8_t press(int pad, const Map &map, uint32_t nowMs);
  uint8_t held(int pad, uint32_t nowMs);          // a later scan with the pad pressed and the finger on it
  uint8_t release(int pad);
  uint8_t atPress(int pad) const;                 // what the last press ran at once
private:
  struct Press { PadActions does; uint32_t at; uint32_t repeatAt; bool holdDone; };
  Press presses_[COUNT];
};

// PF: Rwd and Mute held together forget all phones. Looks at the pads only, never at the map.
const int FORGET_PAD_A = RWD, FORGET_PAD_B = MUTE;
const uint32_t FORGET_HOLD_MS = 10000;
const uint32_t FORGET_TOGETHER_MS = 1000;  // PF4: the second pad comes at most this long after the first

enum HoldStep { HOLD_NONE = 0, HOLD_STARTED, HOLD_DONE, HOLD_CANCELLED };

class ForgetHold {
public:
  ForgetHold();
  HoldStep scan(const bool pressed[COUNT], uint32_t nowMs);  // the debounced pads, once per scan, before their actions
  void stop() { counting_ = false; }                         // refused: the pads stay taken until released
  bool takes(int pad) const { return taken_[pad]; }          // PF6: in this scan the pad does nothing of its own
private:
  bool down_[COUNT], taken_[COUNT];
  uint32_t at_[COUNT];
  bool counting_;
  uint32_t since_;
};

// PF7, PF8: what the end of the hold does, and what the lights tell about the forget. Remembers one that command 0x02
// started and that ended during the hold, so that the hold does not start another.
enum ForgetTell { TELL_NOTHING = 0, TELL_START, TELL_RUNNING, TELL_DONE, TELL_FAILED };

class ForgetWatch {
public:
  ForgetWatch() : phase_(IDLE), ended_(TELL_NOTHING) {}
  void holdBegins() { phase_ = HOLDING; ended_ = TELL_NOTHING; }
  void drop() { phase_ = IDLE; }                      // the hold was cancelled, or its start refused
  ForgetTell holdDone(bool running, bool bondsLeft);  // TELL_START: the caller starts one and shows it running, or drop()
  ForgetTell forgetEnded(bool allGone);               // any forget, whoever started it
private:
  enum Phase { IDLE, HOLDING, SHOWING };
  Phase phase_;
  ForgetTell ended_;
};

}  // namespace pads
