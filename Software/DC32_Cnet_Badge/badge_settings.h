#pragma once
#include <stdint.h>
#include <stddef.h>
#include "led_fx.h"

namespace badge {

const uint8_t PROTO_VERSION = 2;
const uint8_t PROTO_VERSION_V1 = 1;   // 16-byte values still decode (SPEC-IDLE Q1)
const int NUM_PADS = 6;
const int SETTINGS_LEN = 20;
const int SETTINGS_LEN_V1 = 16;
const int PADS_LEN = 13;
const int STATUS_LEN = 10;
const uint32_t PAIR_WINDOW_MS = 60000;

struct Settings {
  uint8_t mode, brightness, fallPxPerS, peakHold10ms, cometPxPerS, beatRatioX10, classicColor100ms, volStep;
  uint8_t touchThreshold[NUM_PADS];
  uint8_t touchHysteresis;
  uint8_t idleAnim, idleSpeedX10, idleCycleMin, idleBrightness;  // SPEC-IDLE Q1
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
// len SETTINGS_LEN (v2) or SETTINGS_LEN_V1 (v1, idle fields = defaults); on error *out is unchanged
DecodeResult decodeSettings(const uint8_t *data, size_t len, Settings *out);
void encodeSettings(const Settings &s, uint8_t out[SETTINGS_LEN]);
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

}  // namespace badge
