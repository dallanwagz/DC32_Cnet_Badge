#include "badge_settings.h"
#include <string.h>

namespace badge {

namespace {

// One limits table for every byte of the SETTINGS characteristic (index = byte offset).
struct FieldLimit { uint8_t min, max, def; };

// byte 0 is the version, fixed at PROTO_VERSION.
const FieldLimit kLimits[SETTINGS_LEN] = {
  { 1,   1,   1 },  // 0  version
  { 0,   3,   0 },  // 1  mode
  { 8,   255, 255 },  // 2  brightness
  { 5,   100, 25 },   // 3  fallPxPerS
  { 0,   200, 60 },   // 4  peakHold10ms
  { 5,   60, 20 },    // 5  cometPxPerS
  { 11,  40, 15 },    // 6  beatRatioX10
  { 3,   100, 15 },   // 7  classicColor100ms
  { 1,   32, 10 },    // 8  volStep
  { 5,   120, 20 },   // 9  touchThreshold[0] (Play)
  { 5,   120, 20 },   // 10 touchThreshold[1] (Rwd)
  { 5,   120, 20 },   // 11 touchThreshold[2] (Fwd)
  { 5,   120, 20 },   // 12 touchThreshold[3] (VDn)
  { 5,   120, 20 },   // 13 touchThreshold[4] (VUp)
  { 5,   120, 20 },   // 14 touchThreshold[5] (Mute)
  { 1,   20, 3 },     // 15 touchHysteresis
};

// P4: every field is clamped to its limits, except mode, which becomes 0 when > 3.
uint8_t clampField(int index, uint8_t v) {
  const FieldLimit &l = kLimits[index];
  if (index == 1) {
    return v > l.max ? 0 : v;
  }
  if (v < l.min) return l.min;
  if (v > l.max) return l.max;
  return v;
}

void putU16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)((v >> 8) & 0xFF);
}

}  // namespace

Settings defaults() {
  Settings s;
  memset(&s, 0, sizeof(s));
  s.mode = kLimits[1].def;
  s.brightness = kLimits[2].def;
  s.fallPxPerS = kLimits[3].def;
  s.peakHold10ms = kLimits[4].def;
  s.cometPxPerS = kLimits[5].def;
  s.beatRatioX10 = kLimits[6].def;
  s.classicColor100ms = kLimits[7].def;
  s.volStep = kLimits[8].def;
  for (int i = 0; i < NUM_PADS; ++i) {
    s.touchThreshold[i] = kLimits[9 + i].def;
  }
  s.touchHysteresis = kLimits[15].def;
  return s;
}

bool equal(const Settings &a, const Settings &b) {
  if (a.mode != b.mode) return false;
  if (a.brightness != b.brightness) return false;
  if (a.fallPxPerS != b.fallPxPerS) return false;
  if (a.peakHold10ms != b.peakHold10ms) return false;
  if (a.cometPxPerS != b.cometPxPerS) return false;
  if (a.beatRatioX10 != b.beatRatioX10) return false;
  if (a.classicColor100ms != b.classicColor100ms) return false;
  if (a.volStep != b.volStep) return false;
  for (int i = 0; i < NUM_PADS; ++i) {
    if (a.touchThreshold[i] != b.touchThreshold[i]) return false;
  }
  if (a.touchHysteresis != b.touchHysteresis) return false;
  return true;
}

DecodeResult decodeSettings(const uint8_t *data, size_t len, Settings *out) {
  if (data == NULL) return DECODE_BAD_LENGTH;
  if (len != (size_t)SETTINGS_LEN) return DECODE_BAD_LENGTH;
  if (data[0] != PROTO_VERSION) return DECODE_BAD_VERSION;
  if (out == NULL) return DECODE_OK;

  Settings s;
  s.mode = clampField(1, data[1]);
  s.brightness = clampField(2, data[2]);
  s.fallPxPerS = clampField(3, data[3]);
  s.peakHold10ms = clampField(4, data[4]);
  s.cometPxPerS = clampField(5, data[5]);
  s.beatRatioX10 = clampField(6, data[6]);
  s.classicColor100ms = clampField(7, data[7]);
  s.volStep = clampField(8, data[8]);
  for (int i = 0; i < NUM_PADS; ++i) {
    s.touchThreshold[i] = clampField(9 + i, data[9 + i]);
  }
  s.touchHysteresis = clampField(15, data[15]);
  *out = s;
  return DECODE_OK;
}

void encodeSettings(const Settings &s, uint8_t out[SETTINGS_LEN]) {
  out[0] = PROTO_VERSION;
  out[1] = clampField(1, s.mode);
  out[2] = clampField(2, s.brightness);
  out[3] = clampField(3, s.fallPxPerS);
  out[4] = clampField(4, s.peakHold10ms);
  out[5] = clampField(5, s.cometPxPerS);
  out[6] = clampField(6, s.beatRatioX10);
  out[7] = clampField(7, s.classicColor100ms);
  out[8] = clampField(8, s.volStep);
  for (int i = 0; i < NUM_PADS; ++i) {
    out[9 + i] = clampField(9 + i, s.touchThreshold[i]);
  }
  out[15] = clampField(15, s.touchHysteresis);
}

void encodePads(const uint16_t raw[NUM_PADS], uint8_t pressedMask, uint8_t out[PADS_LEN]) {
  for (int i = 0; i < NUM_PADS; ++i) {
    putU16(&out[i * 2], raw[i]);
  }
  out[NUM_PADS * 2] = (uint8_t)(pressedMask & 0x3F);
}

void encodeStatus(const Status &st, uint8_t out[STATUS_LEN]) {
  out[0] = PROTO_VERSION;
  out[1] = st.mode > 3 ? 0 : st.mode;
  out[2] = st.connected ? 1 : 0;
  out[3] = st.playing ? 1 : 0;
  out[4] = st.muted ? 1 : 0;
  out[5] = st.volume > 127 ? 127 : st.volume;
  out[6] = st.pairingSecondsLeft > 60 ? 60 : st.pairingSecondsLeft;
  out[7] = (uint8_t)ledfx::MODE_COUNT;
}

ledfx::Config toRendererConfig(const Settings &s) {
  ledfx::Config c;
  c.brightness = s.brightness;
  c.fallPxPerS = s.fallPxPerS;
  c.peakHoldMs = (uint16_t)((uint32_t)s.peakHold10ms * 10u);
  c.cometPxPerS = s.cometPxPerS;
  c.beatRatioX10 = s.beatRatioX10;
  c.classicColorMs = (uint16_t)((uint32_t)s.classicColor100ms * 100u);
  return c;
}

PairingGate::PairingGate() : open_(false), openedAt_(0) {}

void PairingGate::open(uint32_t nowMs) {
  open_ = true;
  openedAt_ = nowMs;
}

void PairingGate::close() {
  open_ = false;
}

bool PairingGate::isOpen(uint32_t nowMs) {
  if (!open_) return false;
  if ((uint32_t)(nowMs - openedAt_) >= PAIR_WINDOW_MS) {
    open_ = false;
    return false;
  }
  return true;
}

uint8_t PairingGate::secondsLeft(uint32_t nowMs) {
  if (!isOpen(nowMs)) return 0;
  uint32_t elapsed = (uint32_t)(nowMs - openedAt_);
  uint32_t remaining = PAIR_WINDOW_MS - elapsed;
  uint32_t secs = (remaining + 999u) / 1000u;
  if (secs > 60u) secs = 60u;
  return (uint8_t)secs;
}

}  // namespace badge
