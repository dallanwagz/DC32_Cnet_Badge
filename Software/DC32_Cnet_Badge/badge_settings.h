#pragma once
#include <stdint.h>
#include <stddef.h>
#include "led_fx.h"
#include "badge_pads.h"

namespace badge {

const uint8_t PROTO_VERSION = 4;      // of SETTINGS (SPEC-PADS PS1)
const uint8_t PROTO_VERSION_V3 = 3;   // 36-byte values still decode (SPEC-V3 V1)
const uint8_t PROTO_VERSION_V2 = 2;   // 20-byte ones
const uint8_t PROTO_VERSION_V1 = 1;   // and 16-byte ones (SPEC-IDLE Q1)
const uint8_t STATUS_VERSION = 2;     // of STATUS and INFO, which did not change with v3 (SPEC-V3 V7, VA10)
const int NUM_PADS = 6;
const int SETTINGS_LEN = 48;
const int SETTINGS_LEN_V3 = 36;
const int SETTINGS_LEN_V2 = 20;
const int SETTINGS_LEN_V1 = 16;
const int PADS_LEN = 13;
const int STATUS_LEN = 10;
const uint32_t PAIR_WINDOW_MS = 60000;

struct Settings {
  uint8_t mode, brightness, fallPxPerS, peakHold10ms, cometPxPerS, beatRatioX10, classicColor100ms, volStep;
  uint8_t touchThreshold[NUM_PADS];
  uint8_t touchHysteresis;
  uint8_t idleAnim, idleSpeedX10, idleCycleMin, idleBrightness;  // SPEC-IDLE Q1
  // SPEC-V3 V1
  uint8_t paletteStops;
  ledfx::Rgb palette[ledfx::MAX_STOPS];
  uint8_t beatFlash, dimAfterMin, dimLevel;
  pads::Map padMap;          // SPEC-PADS PS1
};

struct Status {
  uint8_t mode;
  bool connected, playing, muted;
  uint8_t volume;
  uint8_t pairingSecondsLeft;
  uint8_t idleAnim;          // the idle animation showing now, 0..7 (SPEC-IDLE Q2)
};

enum DecodeResult { DECODE_OK = 0, DECODE_BAD_LENGTH, DECODE_BAD_VERSION };
enum Command { CMD_RESET_SETTINGS = 1, CMD_FORGET_BONDS = 2 };

Settings defaults();
bool equal(const Settings &a, const Settings &b);
// True for the length of a v1, v2, v3 or v4 value
bool settingsLength(size_t len);
// Fields the value does not carry come from `base` (SPEC-V3 V3); on error *out is unchanged. out may be &base.
DecodeResult mergeSettings(const uint8_t *data, size_t len, const Settings &base, Settings *out);
// mergeSettings on top of the defaults
DecodeResult decodeSettings(const uint8_t *data, size_t len, Settings *out);
void encodeSettings(const Settings &s, uint8_t out[SETTINGS_LEN]);
// The v2 and v3 values of the same settings, which older firmware can read (SPEC-V3 B32, SPEC-PADS PS3)
void encodeSettingsV2(const Settings &s, uint8_t out[SETTINGS_LEN_V2]);
void encodeSettingsV3(const Settings &s, uint8_t out[SETTINGS_LEN_V3]);
// The stored settings: `v4` first, then `v3`, then `common` on top. False, and *out unchanged, when none is valid
// (B32, VA8, PS3).
bool loadStored(const uint8_t *common, size_t commonLen, const uint8_t *v3, size_t v3Len,
  const uint8_t *v4, size_t v4Len, Settings *out);
void encodePads(const uint16_t raw[NUM_PADS], uint8_t pressedMask, uint8_t out[PADS_LEN]);
void encodeStatus(const Status &st, uint8_t out[STATUS_LEN]);
ledfx::Config toRendererConfig(const Settings &s);

// The pairing window. Time only through uint32 differences (wrap-safe).
class PairingGate {
public:
  PairingGate();
  void open(uint32_t nowMs);              // (re)opens for PAIR_WINDOW_MS from now
  void close();
  bool isOpen(uint32_t nowMs);            // clears itself once observed expired (cannot reopen on wrap)
  uint8_t secondsLeft(uint32_t nowMs);    // 0 when closed; else ceil(remaining ms / 1000), 1..60
private:
  bool open_;
  uint32_t openedAt_;
};

// What loop() does with the result of a BLE authentication (I12, SPEC-V3 VA11)
struct AuthActions { bool encrypted, wakeLights, bonded; };
AuthActions authActions(bool success, bool pairingOpen);

}  // namespace badge
