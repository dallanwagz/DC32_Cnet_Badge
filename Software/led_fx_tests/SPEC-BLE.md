# BLE settings: specification (P = protocol, S = settings module, C = renderer changes, I = sketch, A = app)

The badge (ESP32, Bluedroid, A2DP already running) adds a BLE GATT server so a phone app can change the LED mode
and other settings. A pairing gate keeps strangers out: new phones can pair only during a 60 s window opened by
holding the Play pad for 3 s. Bonded phones reconnect at any time.

Amended 2026-12-22 by `SPEC-V3.md`: SETTINGS is 36 bytes; 16 and 20 byte writes stay valid.

## P. The protocol (the contract between firmware and app)

- P1 UUIDs (lower case): service `3be38360-8c57-4f88-8836-1d8f82cade6e`; characteristics STATUS
  `3be38361-8c57-4f88-8836-1d8f82cade6e`, SETTINGS `3be38362-8c57-4f88-8836-1d8f82cade6e`, PADS
  `3be38363-8c57-4f88-8836-1d8f82cade6e`, COMMAND `3be38364-8c57-4f88-8836-1d8f82cade6e`. The device advertises
  the service UUID and the name "FONY BITMAN".
- P2 All multi-byte integers are little-endian. PROTO_VERSION = 1.
- P3 STATUS (read, notify; NO encryption needed), 8 bytes:
  `[0] PROTO_VERSION, [1] mode 0..3, [2] a2dp connected 0/1, [3] playing 0/1, [4] muted 0/1, [5] volume 0..127,
  [6] pairing window seconds left 0..60 (0 = closed), [7] number of modes = 4`.
- P4 SETTINGS (read, write; encryption required), 16 bytes, layout and limits:

  | byte | field | min | max | default | meaning |
  |---|---|---|---|---|---|
  | 0 | version | 1 | 1 | 1 | must be PROTO_VERSION |
  | 1 | mode | 0 | 3 | 0 | LED mode (out of range -> 0) |
  | 2 | brightness | 8 | 255 | 255 | output scale, 255 = as designed |
  | 3 | fallPxPerS | 5 | 100 | 25 | bar release speed |
  | 4 | peakHold10ms | 0 | 200 | 60 | peak hold in units of 10 ms |
  | 5 | cometPxPerS | 5 | 60 | 20 | comet speed |
  | 6 | beatRatioX10 | 11 | 40 | 15 | beat threshold ratio x10 |
  | 7 | classicColor100ms | 3 | 100 | 15 | CLASSIC colour period in units of 100 ms |
  | 8 | volStep | 1 | 32 | 10 | volume pad step |
  | 9..14 | touchThreshold[6] | 5 | 120 | 20 | pads in order Play, Rwd, Fwd, VDn, VUp, Mute |
  | 15 | touchHysteresis | 1 | 20 | 3 | touch release hysteresis |

  Decoding: length != 16 -> BAD_LENGTH; byte 0 != 1 -> BAD_VERSION; otherwise every field outside its limits is
  clamped to the nearest limit, except mode, which becomes 0 when > 3.
- P5 PADS (read, notify; encryption required), 13 bytes: six uint16 raw touch readings in pad order (P4), then a
  uint8 mask where bit i set = pad i counts as pressed.
- P6 COMMAND (write; encryption required), 1 byte: `0x01` reset settings to defaults (applied and saved),
  `0x02` forget every bonded phone (the current link is then disconnected). Other values are ignored.
- P7 Test vectors (hex). Both implementations must reproduce these exactly:
  - V1 encode(defaults) = `01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03`
  - V2 decode(`01 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF`) = OK, and encoding the result gives
    `01 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14`
  - V3 decode of 15 bytes `01 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14` = BAD_LENGTH; of 17 bytes (V1 + `00`) =
    BAD_LENGTH; of V1 with byte 0 = `02` = BAD_VERSION; of 0 bytes = BAD_LENGTH.
  - V4 encodePads(raw = 61, 75, 57, 1000, 65535, 0; mask = 0x21) = `3D 00 4B 00 39 00 E8 03 FF FF 00 00 21`
  - V5 encodeStatus(mode 2, connected 1, playing 0, muted 1, volume 127, secondsLeft 60) =
    `01 02 01 00 01 7F 3C 04`
  - V6 decode(V1) = defaults; decode(encode(s)) = s for every s whose fields are within limits.

## S. Settings module: `badge_settings.h` / `badge_settings.cpp` (pure C++11, host-testable)

No Arduino/ESP-IDF includes (only <stdint.h>, <stddef.h>, <string.h> and "led_fx.h"). Exact interface:

```cpp
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "led_fx.h"

namespace badge {

const uint8_t PROTO_VERSION = 1;
const int NUM_PADS = 6;
const int SETTINGS_LEN = 16;
const int PADS_LEN = 13;
const int STATUS_LEN = 8;
const uint32_t PAIR_WINDOW_MS = 60000;

struct Settings {
  uint8_t mode, brightness, fallPxPerS, peakHold10ms, cometPxPerS, beatRatioX10, classicColor100ms, volStep;
  uint8_t touchThreshold[NUM_PADS];
  uint8_t touchHysteresis;
};

struct Status {
  uint8_t mode;
  bool connected, playing, muted;
  uint8_t volume;
  uint8_t pairingSecondsLeft;
};

enum DecodeResult { DECODE_OK = 0, DECODE_BAD_LENGTH, DECODE_BAD_VERSION };
enum Command { CMD_RESET_SETTINGS = 1, CMD_FORGET_BONDS = 2 };

Settings defaults();
bool equal(const Settings &a, const Settings &b);
DecodeResult decodeSettings(const uint8_t *data, size_t len, Settings *out);  // on error *out is unchanged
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
```

- S1 defaults() returns the P4 defaults. equal() compares every field.
- S2 decodeSettings/encodeSettings follow P4 exactly and reproduce V1-V3 and V6. decode with data == NULL and
  len == 0 returns BAD_LENGTH.
- S3 encodePads follows P5 and reproduces V4. encodeStatus follows P3 and reproduces V5; booleans encode as 0/1,
  volume above 127 encodes as 127, secondsLeft above 60 as 60, mode above 3 as 0.
- S4 toRendererConfig: brightness, fallPxPerS, cometPxPerS, beatRatioX10 copy across; peakHoldMs = peakHold10ms *
  10; classicColorMs = classicColor100ms * 100. toRendererConfig(defaults()) equals ledfx::defaultConfig().
- S5 PairingGate: closed after construction. open(t) then isOpen(t + d) is true for d < PAIR_WINDOW_MS and false
  for d >= PAIR_WINDOW_MS; secondsLeft(t) = 60, secondsLeft(t + 1) = 60, secondsLeft(t + 59001) = 1,
  secondsLeft(t + 59999) = 1, secondsLeft(t + 60000) = 0. close() closes it. Works across the 2^32 wrap.

## C. Renderer changes (led_fx.h / led_fx.cpp). Everything in SPEC.md stays true at the default config.

- C1 Add to namespace ledfx:
  ```cpp
  struct Config {
    uint8_t brightness;      // 255 = unchanged output
    uint8_t fallPxPerS;      // replaces FALL_PX_PER_S
    uint16_t peakHoldMs;     // replaces PEAK_HOLD_MS
    uint8_t cometPxPerS;     // replaces COMET_SPEED_PX_PER_S
    uint8_t beatRatioX10;    // replaces BEAT_RATIO (ratio = beatRatioX10 / 10.0f)
    uint16_t classicColorMs; // replaces CLASSIC_COLOR_MS
  };
  Config defaultConfig();    // {255, 25, 600, 20, 15, 1500}
  ```
  and to Renderer: `void setConfig(const Config &c); Config config() const;` A new Renderer uses defaultConfig().
  The old constants stay (they are the defaults). setConfig takes effect from the next render; it does not reset
  any animation state. Values are used as given (the settings module already clamped them), except that
  fallPxPerS, cometPxPerS, beatRatioX10 and classicColorMs of 0 are treated as 1, so nothing divides by zero or stalls.
- C2 Brightness: after the whole frame is drawn (and after R1's limit), every channel = channel * brightness / 255
  (integer). At 255 the output is unchanged.
- C3 Add `EVENT_BONDED` to enum Event (value 3) and `void setPairing(bool open);` to Renderer (starts closed).
- C4 New precedence (R8), first match wins:
  0a. An overlay from EVENT_BONDED is active (R11 timing) -> every pixel (0, 120, 0).
  0b. Pairing is open -> PAIRING: a phase accumulator advances by dt modulo 1000 (every render, per R5); d = phase
      <= 500 ? phase : 1000 - phase; k = 10 + (d * 110 + 250) / 500; every pixel (0, 0, k).
  Then R8's steps 1-5 unchanged (EVENT_BONDED never draws there).
- C5 R4 wrap invariance and R3 determinism must also hold for setConfig/setPairing calls.

## I. Sketch integration (DC32_Cnet_Badge.ino)

- I10 BLE server per P1-P6 using the Arduino BLE library (BLEDevice/BLEServer/BLE2902/BLESecurity). Started after
  a2dp_sink.start(). Advertising interval 500 ms (800 units), restarted after every connect and disconnect (up to
  the stack's limit of links).
- I11 Security: BLESecurity with ESP_LE_AUTH_REQ_SC_BOND, ESP_IO_CAP_NONE (Just Works), init and resp keys
  ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK. SETTINGS, PADS and COMMAND use encrypted read/write permissions
  (ESP_GATT_PERM_READ_ENCRYPTED / ESP_GATT_PERM_WRITE_ENCRYPTED); STATUS uses plain read. A BLESecurityCallbacks
  subclass: onSecurityRequest() returns true only while the pairing gate is open; onConfirmPIN returns the same;
  onAuthenticationComplete with success while the gate is open closes the gate and queues EVENT_BONDED.
- I12 A link that is not encrypted 30 s after connecting is disconnected (so a stranger cannot hold a slot).
- I13 Play pad: a tap (released before PAIR_HOLD_MS = 3000) toggles play/pause on RELEASE; holding for
  PAIR_HOLD_MS opens the pairing gate (and renderer.setPairing(true)) once per hold, and that hold's release does
  nothing else. The renderer's pairing flag follows gate.isOpen() every frame.
- I14 Everything a BLE callback receives (settings writes, commands, auth results, connect/disconnect) is handed
  to loop() through variables guarded by a portMUX (or std::atomic); BLE callbacks never touch the renderer,
  Preferences, the NeoPixels or the A2DP sink directly.
- I15 Applying settings in loop(): renderer.setMode(mode) when it changed, renderer.setConfig(toRendererConfig()),
  each TouchButton's threshold from touchThreshold[], hysteresis from touchHysteresis, the volume step from
  volStep. TOUCH_THRESHOLD, TOUCH_HYSTERESIS and VOL_STEP stay as the defaults' source of truth in the comments
  only; the code reads the live settings.
- I16 Persistence: the encoded 16-byte settings are stored with Preferences (namespace "ledfx", key "settings"),
  2 s after the last change (from BLE or from a Fwd/Rwd mode change). At boot: load and decode them; if missing or
  invalid, start from defaults() with mode taken from the old "mode" key if present.
- I17 STATUS and PADS: values are refreshed every 200 ms in loop() with setValue; notify() is sent only when the
  value changed (STATUS) or every refresh while a phone is subscribed (PADS).
- I18 COMMAND 0x01 restores defaults (applied, saved, SETTINGS value updated); 0x02 removes every bond
  (esp_ble_get_bond_device_list / esp_ble_remove_bond_device) and disconnects the current BLE link.
- I19 The debug line adds `ble:<links> pair:<secondsLeft>`.
- I20 Everything else in the sketch is unchanged.

## Amendments after review (B1..B9; these override anything above that disagrees)

- B1 (S2) encodeSettings applies the same clamping as decode (P4, mode > 3 -> 0) and always writes byte 0 = 1.
- B2 (S2) decodeSettings with data == NULL returns DECODE_BAD_LENGTH for any len. With out == NULL it validates and
  returns the result without writing anything.
- B3 (S3) encodePads writes pressedMask & 0x3F.
- B4 (S5) secondsLeft() clears the gate when it observes expiry, exactly like isOpen().
- B5 (C1) setConfig stores the struct verbatim (config() returns what was set); the zero-as-1 rule applies where
  the values are used.
- B6 (C1, amends A3 of SPEC.md) CLASSIC picks at most one colour per render: when the timer is >= classicColorMs, one
  new C is picked and timer %= classicColorMs. (At the default 1500 ms and dt <= 1000 this equals A3.)
- B7 (C1, amends A2) The peak index K never increases except when a new top is >= K: the A2 formula's result is
  K = min(K, formula), so raising peakHoldMs mid-fall cannot move the dot up.
- B8 (C3/C4) EVENT_BONDED uses R11's single overlay slot: a later notify/nextMode/prevMode replaces it, and it
  replaces earlier overlays.
- B9 (C4, A12) The overlay expiry test (in.nowMs - t >= OVERLAY_MS -> clear) runs on every render, whichever picture
  is shown.

- B10 (P1, P6, I14, I18; 2026-12-22) SPEC-PLAYER.md adds three characteristics and the commands 0x20..0x26. COMMAND
  writes must now have the exact length for their command (N4); 0x01 and 0x02 stay 1 byte. Commands go through a queue
  (N8) instead of a single slot, so two quick writes both run.
- B11 (P1, P6, I11, I18; 2026-12-22) SPEC-PAIR.md: the link-key bit may join the key distribution of a granted pairing (K2..K5), so that
  the phone's audio key comes out of the same pairing; the 60 s window still decides who may pair. Command 0x02 also removes the Classic
  bonds and ends the audio (K6). New characteristic AUDIO_LINK, command 0x27. Advertising no longer says "BR/EDR not supported" (K13).

## A. The phone app (Flutter, `Software/badge_app/`)

- A1 Flutter app "Fony Bitman", package `fony_bitman`, Android applicationId / iOS bundle id
  `com.dallanwagz.fonybitman`. iOS 13+, Android minSdk 21. BLE through `flutter_reactive_ble`; no other runtime
  dependencies besides Flutter itself.
- A2 `lib/protocol.dart` (pure Dart, no Flutter imports): the P1 UUIDs as strings; `class BadgeSettings` with the
  P4 fields (touchThreshold as a List<int> of 6), `static BadgeSettings defaults()`, `Uint8List encode()`,
  `static DecodeResult decode(List<int> bytes, BadgeSettings? out)`-style API of the implementer's choice that
  reports OK / badLength / badVersion and clamps per P4; `class BadgeStatus` decoded from P3 (8 bytes; other
  lengths -> null); `class PadReadings` decoded from P5 (13 bytes; other lengths -> null) with raw[6] and
  pressed[6]; a limits table (min, max, default, label) per settings field that the UI uses for its sliders.
  It must reproduce every P7 vector (decode of V5 gives the V5 values; decode of V4 gives the V4 values).
- A3 `lib/badge_link.dart`: an abstract `BadgeLink` (scan for badges advertising the service, connect, read
  status/settings, write settings, send a command, streams of status and pad readings, disconnect, and an error
  type for "pairing refused / not bonded"), one implementation over flutter_reactive_ble, and `FakeBadgeLink` for
  tests that keeps a settings blob in memory and decodes/encodes with protocol.dart.
- A4 (screens replaced by SPEC-APP.md, 2026-12-22) Screens:
  - Scan: lists nearby badges (name, signal strength) and, from STATUS, whether the pairing window is open.
    Tapping one connects. If the badge refuses to pair, explain: "Hold Play for 3 seconds until the lights pulse
    blue, then tap Retry", with a Retry button.
  - Badge (three tabs, a header showing audio connected / playing / muted / volume from STATUS):
    - Lights: the four modes as selectable cards (Gradient, Classic, Rainbow, Comets) and sliders for
      brightness, fall speed, peak hold (shown in ms), comet speed, beat sensitivity (ratio shown with one
      decimal), classic colour period (shown in seconds).
    - Pads: six live bars of the raw readings with each pad's threshold marked, a pressed indicator per pad,
      a threshold slider per pad and a hysteresis slider. Subscribes to PADS only while this tab is visible.
    - Settings: volume step slider; "Reset to defaults" (COMMAND 0x01, with a confirm dialog); "Forget all
      phones" (COMMAND 0x02, with a confirm dialog explaining every phone must pair again).
  - A slider change writes the whole 16-byte SETTINGS value at most once per 300 ms while dragging and once on
    release; the UI then shows what the badge reports back (re-read after write).
- A5 Platform setup: Android manifest BLUETOOTH_SCAN (neverForLocation), BLUETOOTH_CONNECT, and
  ACCESS_FINE_LOCATION with maxSdkVersion 30; iOS Info.plist NSBluetoothAlwaysUsageDescription.
- A6 Tests (`flutter test`): protocol tests reproducing P7; widget tests driving the screens with FakeBadgeLink
  (selecting a mode card writes a SETTINGS value whose byte 1 is that mode; moving a slider writes a clamped
  value; the reset button sends 0x01 only after confirming; a refused pairing shows the Retry instructions).
