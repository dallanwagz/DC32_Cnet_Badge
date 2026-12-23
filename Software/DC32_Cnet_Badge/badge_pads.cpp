#include "badge_pads.h"
#include <string.h>

namespace pads {

namespace {
// Something a person can choose: every action but ACT_PAIR
bool assignable(uint8_t action) { return action < ACT_COUNT; }
}  // namespace

Map defaultMap() {
  const Map m = { {
    { ACT_PLAY_PAUSE, ACT_PAIR },
    { ACT_PREV_TRACK, ACT_PREV_LOOK },
    { ACT_NEXT_TRACK, ACT_NEXT_LOOK },
    { ACT_VOLUME_DOWN, ACT_NONE },
    { ACT_VOLUME_UP, ACT_NONE },
    { ACT_MUTE, ACT_NONE },
  } };
  return m;
}

bool equal(const Map &a, const Map &b) { return memcmp(&a, &b, sizeof(Map)) == 0; }

bool repeats(uint8_t action) {
  return action == ACT_VOLUME_UP || action == ACT_VOLUME_DOWN || action == ACT_BRIGHTER || action == ACT_DARKER;
}

Map correct(const Map &m, const Map &base) {
  Map out = m;
  for (int i = 0; i < COUNT; ++i) {
    PadActions &p = out.pad[i];
    if (!assignable(p.tap)) p.tap = base.pad[i].tap;
    if (!assignable(p.hold)) p.hold = base.pad[i].hold;
    if (i == PLAY) {
      if (repeats(p.tap)) p.tap = base.pad[i].tap;
      p.hold = ACT_PAIR;
    }
    if (repeats(p.tap)) p.hold = ACT_NONE;
  }
  return out;
}

uint8_t stepBrightness(uint8_t brightness, bool up) {
  const int v = (int)brightness + (up ? BRIGHTNESS_STEP : -(int)BRIGHTNESS_STEP);
  return (uint8_t)(v < 8 ? 8 : v > 255 ? 255 : v);
}

Dispatcher::Dispatcher() { memset(presses_, 0, sizeof(presses_)); }

uint8_t Dispatcher::press(int pad, const Map &map, uint32_t nowMs) {
  Press &p = presses_[pad];
  p.does = map.pad[pad];
  if (pad == PLAY) p.does.hold = ACT_PAIR;  // PM5: whatever the map says
  p.at = nowMs;
  p.repeatAt = nowMs + REPEAT_DELAY_MS;
  p.holdDone = false;
  return p.does.hold == ACT_NONE ? p.does.tap : ACT_NONE;
}

uint8_t Dispatcher::held(int pad, uint32_t nowMs) {
  Press &p = presses_[pad];
  if (p.does.hold == ACT_NONE) {
    if (!repeats(p.does.tap) || (int32_t)(nowMs - p.repeatAt) < 0) return ACT_NONE;
    p.repeatAt = nowMs + REPEAT_MS;
    return p.does.tap;
  }
  if (p.holdDone || (uint32_t)(nowMs - p.at) < (pad == PLAY ? PAIR_HOLD_MS : HOLD_MS)) return ACT_NONE;
  p.holdDone = true;
  return p.does.hold;
}

uint8_t Dispatcher::release(int pad) {
  const Press &p = presses_[pad];
  return p.does.hold == ACT_NONE || p.holdDone ? (uint8_t)ACT_NONE : p.does.tap;
}

}  // namespace pads
