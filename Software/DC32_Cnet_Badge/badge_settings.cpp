#include "badge_settings.h"
#include <string.h>

namespace badge {

namespace {

// One limits table for every byte of the SETTINGS characteristic (index = byte offset).
struct FieldLimit { uint8_t min, max, def; };

// byte 0 is the version, fixed at PROTO_VERSION. Bytes 16..19 are v2 (SPEC-IDLE Q1), 20..35 v3 (SPEC-V3 V1).
// The pad map after them has rules of its own (SPEC-PADS PM6).
const FieldLimit kLimits[SETTINGS_LEN_V3] = {
  { PROTO_VERSION, PROTO_VERSION, PROTO_VERSION },  // 0  version
  { 0,   ledfx::MODE_COUNT - 1, 0 },  // 1  mode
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
  { 0,   8,  8 },     // 16 idleAnim (8 = cycle)
  { 2,   40, 10 },    // 17 idleSpeedX10
  { 1,   60, 2 },     // 18 idleCycleMin
  { 8,   255, 255 },  // 19 idleBrightness
  { 0,   ledfx::MAX_STOPS, 0 },  // 20 paletteStops
  { 0,   255, 0x3A }, { 0, 255, 0x1F }, { 0, 255, 0xFF },  // 21 palette[0]
  { 0,   255, 0xC8 }, { 0, 255, 0x1F }, { 0, 255, 0xE0 },  // 24 palette[1]
  { 0,   255, 0xFF }, { 0, 255, 0x2E }, { 0, 255, 0x88 },  // 27 palette[2]
  { 0,   255, 0xFF }, { 0, 255, 0x9A }, { 0, 255, 0x2E },  // 30 palette[3]
  { 0,   1,   0 },    // 33 beatFlash
  { 0,   240, 0 },    // 34 dimAfterMin
  { 0,   255, 32 },   // 35 dimLevel
};

// P4: every field is clamped to its limits, except mode, which becomes 0 when out of range.
// (idleAnim above 8 clamps to 8, which is its max, so the general rule covers it.)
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
  s.idleAnim = kLimits[16].def;
  s.idleSpeedX10 = kLimits[17].def;
  s.idleCycleMin = kLimits[18].def;
  s.idleBrightness = kLimits[19].def;
  s.paletteStops = kLimits[20].def;
  for (int i = 0; i < ledfx::MAX_STOPS; ++i) {
    s.palette[i].r = kLimits[21 + 3 * i].def;
    s.palette[i].g = kLimits[22 + 3 * i].def;
    s.palette[i].b = kLimits[23 + 3 * i].def;
  }
  s.beatFlash = kLimits[33].def;
  s.dimAfterMin = kLimits[34].def;
  s.dimLevel = kLimits[35].def;
  s.padMap = pads::defaultMap();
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
  if (a.idleAnim != b.idleAnim) return false;
  if (a.idleSpeedX10 != b.idleSpeedX10) return false;
  if (a.idleCycleMin != b.idleCycleMin) return false;
  if (a.idleBrightness != b.idleBrightness) return false;
  if (a.paletteStops != b.paletteStops) return false;
  if (memcmp(a.palette, b.palette, sizeof(a.palette)) != 0) return false;
  if (a.beatFlash != b.beatFlash) return false;
  if (a.dimAfterMin != b.dimAfterMin) return false;
  if (a.dimLevel != b.dimLevel) return false;
  return pads::equal(a.padMap, b.padMap);
}

bool settingsLength(size_t len) {
  return len == (size_t)SETTINGS_LEN || len == (size_t)SETTINGS_LEN_V3 || len == (size_t)SETTINGS_LEN_V2 ||
    len == (size_t)SETTINGS_LEN_V1;
}

DecodeResult decodeSettings(const uint8_t *data, size_t len, Settings *out) {
  return mergeSettings(data, len, defaults(), out);
}

DecodeResult mergeSettings(const uint8_t *data, size_t len, const Settings &base, Settings *out) {
  if (data == NULL || !settingsLength(len)) return DECODE_BAD_LENGTH;
  const uint8_t version = len == (size_t)SETTINGS_LEN ? PROTO_VERSION
                        : len == (size_t)SETTINGS_LEN_V3 ? PROTO_VERSION_V3
                        : len == (size_t)SETTINGS_LEN_V2 ? PROTO_VERSION_V2 : PROTO_VERSION_V1;
  if (data[0] != version) return DECODE_BAD_VERSION;
  if (out == NULL) return DECODE_OK;

  Settings s = base;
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
  if (version >= PROTO_VERSION_V2) {
    s.idleAnim = clampField(16, data[16]);
    s.idleSpeedX10 = clampField(17, data[17]);
    s.idleCycleMin = clampField(18, data[18]);
    s.idleBrightness = clampField(19, data[19]);
  }
  if (version >= PROTO_VERSION_V3) {
    s.paletteStops = clampField(20, data[20]);
    for (int i = 0; i < ledfx::MAX_STOPS; ++i) {
      s.palette[i].r = data[21 + 3 * i];
      s.palette[i].g = data[22 + 3 * i];
      s.palette[i].b = data[23 + 3 * i];
    }
    s.beatFlash = clampField(33, data[33]);
    s.dimAfterMin = clampField(34, data[34]);
    s.dimLevel = data[35];
  }
  if (version >= PROTO_VERSION) {
    pads::Map map;
    for (int i = 0; i < pads::COUNT; ++i) {
      map.pad[i].tap = data[36 + 2 * i];
      map.pad[i].hold = data[37 + 2 * i];
    }
    s.padMap = pads::correct(map, base.padMap);
  }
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
  out[16] = clampField(16, s.idleAnim);
  out[17] = clampField(17, s.idleSpeedX10);
  out[18] = clampField(18, s.idleCycleMin);
  out[19] = clampField(19, s.idleBrightness);
  out[20] = clampField(20, s.paletteStops);
  for (int i = 0; i < ledfx::MAX_STOPS; ++i) {
    out[21 + 3 * i] = s.palette[i].r;
    out[22 + 3 * i] = s.palette[i].g;
    out[23 + 3 * i] = s.palette[i].b;
  }
  out[33] = clampField(33, s.beatFlash);
  out[34] = clampField(34, s.dimAfterMin);
  out[35] = s.dimLevel;
  const pads::Map map = pads::correct(s.padMap, pads::defaultMap());
  for (int i = 0; i < pads::COUNT; ++i) {
    out[36 + 2 * i] = map.pad[i].tap;
    out[37 + 2 * i] = map.pad[i].hold;
  }
}

void encodeSettingsV2(const Settings &s, uint8_t out[SETTINGS_LEN_V2]) {
  uint8_t all[SETTINGS_LEN];
  encodeSettings(s, all);
  memcpy(out, all, SETTINGS_LEN_V2);
  out[0] = PROTO_VERSION_V2;
}

void encodeSettingsV3(const Settings &s, uint8_t out[SETTINGS_LEN_V3]) {
  uint8_t all[SETTINGS_LEN];
  encodeSettings(s, all);
  memcpy(out, all, SETTINGS_LEN_V3);
  out[0] = PROTO_VERSION_V3;
}

bool loadStored(const uint8_t *common, size_t commonLen, const uint8_t *v3, size_t v3Len,
    const uint8_t *v4, size_t v4Len, Settings *out) {
  Settings s = defaults();
  const bool gotV4 = mergeSettings(v4, v4Len, s, &s) == DECODE_OK;
  const bool gotV3 = mergeSettings(v3, v3Len, s, &s) == DECODE_OK;
  const bool gotCommon = mergeSettings(common, commonLen, s, &s) == DECODE_OK;
  if (!gotV4 && !gotV3 && !gotCommon) return false;
  *out = s;
  return true;
}

void encodePads(const uint16_t raw[NUM_PADS], uint8_t pressedMask, uint8_t out[PADS_LEN]) {
  for (int i = 0; i < NUM_PADS; ++i) {
    putU16(&out[i * 2], raw[i]);
  }
  out[NUM_PADS * 2] = (uint8_t)(pressedMask & 0x3F);
}

void encodeStatus(const Status &st, uint8_t out[STATUS_LEN]) {
  out[0] = STATUS_VERSION;
  out[1] = st.mode >= (uint8_t)ledfx::MODE_COUNT ? 0 : st.mode;
  out[2] = st.connected ? 1 : 0;
  out[3] = st.playing ? 1 : 0;
  out[4] = st.muted ? 1 : 0;
  out[5] = st.volume > 127 ? 127 : st.volume;
  out[6] = st.pairingSecondsLeft > 60 ? 60 : st.pairingSecondsLeft;
  out[7] = (uint8_t)ledfx::MODE_COUNT;
  out[8] = (uint8_t)ledfx::IDLE_COUNT;
  out[9] = st.idleAnim >= (uint8_t)ledfx::IDLE_COUNT ? 0 : st.idleAnim;
}

ledfx::Config toRendererConfig(const Settings &s) {
  ledfx::Config c;
  c.brightness = s.brightness;
  c.fallPxPerS = s.fallPxPerS;
  c.peakHoldMs = (uint16_t)((uint32_t)s.peakHold10ms * 10u);
  c.cometPxPerS = s.cometPxPerS;
  c.beatRatioX10 = s.beatRatioX10;
  c.classicColorMs = (uint16_t)((uint32_t)s.classicColor100ms * 100u);
  c.idleAnim = s.idleAnim;
  c.idleSpeedX10 = s.idleSpeedX10;
  c.idleCycleMin = s.idleCycleMin;
  c.idleBrightness = s.idleBrightness;
  c.paletteStops = s.paletteStops;
  memcpy(c.palette, s.palette, sizeof(c.palette));
  c.beatFlash = s.beatFlash;
  c.dimAfterMin = s.dimAfterMin;
  c.dimLevel = s.dimLevel;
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

AuthActions authActions(bool success, bool pairingOpen) {
  AuthActions a = { success, success, success && pairingOpen };
  return a;
}

}  // namespace badge
