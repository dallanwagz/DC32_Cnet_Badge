# LED effects overhaul: specification (rules R1..R30, I1..I9)

Hardware: ESP32 badge, two 8-pixel WS2812 sticks wired IN PARALLEL on GPIO16, so there are 8 addressable
positions, mirrored on the left and right sticks. Physical pixel 0 is at the TOP of each stick.

The renderer is a pure C++11 module `led_fx.h` + `led_fx.cpp` with NO Arduino or ESP-IDF includes (only
<stdint.h>, <string.h>, <math.h>), so it compiles on a desktop with `clang++ -std=c++11`. It is placed in the sketch
folder next to the .ino. Logical index 0 = BOTTOM pixel, 7 = TOP pixel.

## The interface (exact; do not change names, types or values)

```cpp
#pragma once
#include <stdint.h>

namespace ledfx {

const int NUM_LEDS = 8;
const int LEVEL_MAX = NUM_LEDS * 256;        // levels are in 1/256 pixel units: 0..2048
const int MAX_PIXEL_SUM = 255;               // r + g + b of every output pixel is <= this
const float TOP_DB = -3.0f;                  // peak (dBFS) that fills all 8 pixels
const float FLOOR_DB = -39.0f;               // peak (dBFS) at level 0
const int FALL_PX_PER_S = 25;                // bar release speed
const uint32_t PEAK_HOLD_MS = 600;
const uint32_t PEAK_FALL_MS = 80;
const uint32_t CLASSIC_COLOR_MS = 1500;
const uint32_t SCAN_PERIOD_MS = 2000;
const uint32_t BREATHE_PERIOD_MS = 4000;
const uint32_t OVERLAY_MS = 1200;
const float BEAT_RATIO = 1.5f;
const uint16_t BEAT_MIN = 1000;
const uint32_t BEAT_GAP_MS = 150;
const uint32_t BEAT_AVG_MS = 1000;
const int COMET_SPEED_PX_PER_S = 20;
const int MAX_COMETS = 4;

struct Rgb { uint8_t r, g, b; };

struct Inputs {
  uint32_t nowMs;      // millis(); wraps at 2^32
  uint16_t peak;       // 0..32767: full-band peak of the audio since the last frame
  uint16_t bassPeak;   // 0..32767: peak of the low-passed audio since the last frame
  bool connected;      // a phone is connected
  bool playing;        // the phone is playing
  bool muted;          // the badge's mute is on
  uint8_t volume;      // 0..127
};

enum Mode { MODE_GRADIENT = 0, MODE_CLASSIC, MODE_RAINBOW, MODE_COMET, MODE_COUNT };
enum Event { EVENT_VOLUME = 0, EVENT_MUTE, EVENT_MODE };

// 0..LEVEL_MAX for a peak (R6)
uint16_t peakToLevel(uint16_t peak);
// The colour wheel of the original firmware (R7)
Rgb wheel(uint8_t pos);

class Renderer {
public:
  explicit Renderer(uint32_t seed);
  void setMode(int mode);             // out of range -> MODE_GRADIENT; no overlay
  Mode mode() const;
  void nextMode(uint32_t nowMs);      // wraps; starts an EVENT_MODE overlay
  void prevMode(uint32_t nowMs);      // wraps; starts an EVENT_MODE overlay
  void notify(Event event, uint32_t nowMs);
  void render(const Inputs &in, Rgb out[NUM_LEDS]);
private:
  // implementation-defined state (fixed size; no heap)
};

}  // namespace ledfx
```

The private section may hold any fixed-size members. Helper functions may be added in led_fx.cpp (static or in an
anonymous namespace). Nothing else may be added to the public interface.

## General rules

- R1 Every output pixel has r + g + b <= MAX_PIXEL_SUM (255), in every state and mode. (The 16 LEDs run off the
  ESP32 board's 3.3 V regulator; the original firmware never exceeded this.)
- R2 render() writes all NUM_LEDS entries of out[] and never reads them first.
- R3 Determinism: two Renderers built with the same seed and given the same calls (setMode/nextMode/prevMode/
  notify/render, same arguments, same order) produce identical output. No rand(), no globals, no clocks.
  Randomness comes from a xorshift32 generator in the Renderer seeded with `seed` (seed 0 is replaced by 1).
- R4 Time is used only through unsigned differences of nowMs values. Adding the same constant (mod 2^32) to every
  nowMs passed in (render and notify/nextMode/prevMode) gives identical output, including across the 2^32 wrap.
- R5 dt for a render call is `in.nowMs - previous render's in.nowMs` (uint32 subtraction), clamped to at most
  1000 ms. The first render after construction has dt = 0. All animation state advances by dt on EVERY render call,
  whatever is displayed (R8), so hidden state never jumps when the display switches between states.
- R6 peakToLevel(p): 0 if p == 0; otherwise db = 20*log10(p / 32767), level = (db - FLOOR_DB) / (TOP_DB - FLOOR_DB)
  * LEVEL_MAX, clamped to 0..LEVEL_MAX, rounded to nearest. (Tests allow +-2.)
- R7 wheel(pos), exactly the original:
  `p = 255 - pos; if p < 85: (255 - p*3, 0, p*3); else if p < 170: p -= 85, (0, p*3, 255 - p*3);
   else: p -= 170, (p*3, 255 - p*3, 0)`.
- Scaling a colour c by f/256 means each channel = channel * f / 256 (integer, floor).

## Which picture is shown (R8), first match wins

1. `!in.connected` -> SCANNER (R9). Audio, mute, mode and overlays are ignored.
2. An overlay is active (R11) -> OVERLAY.
3. `in.muted` -> MUTED: pixel 0 = (40, 0, 0), all others (0, 0, 0).
4. `!in.playing` -> BREATHE (R10).
5. Otherwise the current mode's effect (R12..R16).

- R9 SCANNER: a phase accumulator advances by dt modulo SCAN_PERIOD_MS (starts at 0). x = phase / 1000.0
  (0 <= x < 2); pos = x < 1 ? x * 7 : (2 - x) * 7; head = (int)(pos + 0.5). Pixel head = (0, 0, 120); pixels at
  head - 1 and head + 1 (if in range) = (0, 0, 20); all others (0, 0, 0).
- R10 BREATHE: a phase accumulator advances by dt modulo BREATHE_PERIOD_MS (starts at 0).
  tri = 1 - |2 * phase / BREATHE_PERIOD_MS - 1|; k = (int)(60 * tri + 0.5); every pixel = (0, k, k).

## Overlays (R11)

- notify(event, t) and nextMode/prevMode(t) (which use EVENT_MODE) record the event and t, replacing any earlier
  overlay. An overlay is active while `in.nowMs - t < OVERLAY_MS` (uint32 subtraction). Before the first event
  there is no overlay, whatever nowMs is.
- EVENT_VOLUME and EVENT_MUTE draw: if in.muted, pixel 0 = (120, 0, 0) and all others off. Otherwise a volume bar:
  V = in.volume * LEVEL_MAX / 127 (integer); n = V / 256, f = V % 256; pixels i < n = (70, 70, 70); pixel n (if
  n < NUM_LEDS) = (70, 70, 70) scaled by f/256; others off. The bar uses in.volume at render time.
- EVENT_MODE draws pixels 0..mode() = (120, 0, 120), others off.

## The smoothed level (shared by GRADIENT, CLASSIC and RAINBOW)

- R12 L starts at 0. Each render: T = peakToLevel(in.peak). If T >= L then L = T, else
  L = max(T, L - FALL_PX_PER_S * 256 * dt / 1000) (integer arithmetic; dt per R5). L updates on every render call
  in every state (R5).

## Effects

- R13 GRADIENT. Palette: P[i] = (r, 255 - r, 0) with r = i * 255 / 7 (integer), so P[0] = (0,255,0) green at the
  bottom and P[7] = (255,0,0) red at the top. n = L / 256, f = L % 256. Pixels i < n = P[i]; pixel n (if n < 8) =
  P[n] scaled by f/256; others off.
  Peak hold: top = L > 0 ? (L - 1) / 256 : -1. A peak index K starts at -1. Each render: if top >= K then K = top
  and holdStart = now; else if now - holdStart >= PEAK_HOLD_MS, K drops by 1 every PEAK_FALL_MS (measured from
  holdStart + PEAK_HOLD_MS) until it is <= top or -1. If K > top, pixel K = (85, 85, 85). K updates every render
  call (R5).
- R14 CLASSIC (the original look). n = (L + 128) / 256 pixels from the bottom are lit in one colour C, others off.
  C = wheel(random byte). The first render picks C; a new C is picked when CLASSIC_COLOR_MS or more have passed
  since the last pick (time measured by accumulating dt).
- R15 RAINBOW. B = L * 255 / LEVEL_MAX. Pixel i = wheel((hueBase + i * 32) & 255) scaled by B / 256 (B = 255
  gives scale 255/256, fine). hueBase (a float, starts at 0) advances each render by (64 + 192 * L / LEVEL_MAX)
  * dt / 1000 hue units, modulo 256.
- R16 COMET (beat comets). Beat detector, each render, in this order:
  1. beat = in.bassPeak >= BEAT_MIN and in.bassPeak > avg * BEAT_RATIO and (no beat yet or time since the last
     beat >= BEAT_GAP_MS). avg is a float starting at 0.
  2. avg += (in.bassPeak - avg) * min(1, dt / BEAT_AVG_MS).
  3. Every live comet moves pos += COMET_SPEED_PX_PER_S * dt / 1000.0 (float); a comet with
     pos - 3 > NUM_LEDS - 1 is removed.
  4. On a beat, spawn a comet at pos = 0 with colour wheel(random byte); if MAX_COMETS are alive, it replaces the
     one with the largest pos.
  Drawing: start from all off. For each comet and k = 0..3: idx = (int)floor(pos) - k; if 0 <= idx < 8, its
  colour scaled by (256 >> k)/256 (k = 0 is full colour, saturate scale 256 to 255/256 or full: either is fine)
  is merged into pixel idx by per-channel max. Afterwards, any pixel with r+g+b > 255 is scaled down to meet R1.
  The detector and comets update every render call (R5).

## Amendments after review (these override anything above that disagrees)

- A1 (R8.1) While disconnected, audio still drives the hidden state (L, K, the beat detector, comets) per R5; it is
  ignored only for what is drawn.
- A2 (R13) Peak hold timing uses accumulated dt (per R5), not raw nowMs. Let `held` = ms accumulated since the last
  time top >= K set K = top (that moment sets held = 0 and Kheld = K). When held >= PEAK_HOLD_MS:
  K = max(-1, Kheld - 1 - (held - PEAK_HOLD_MS) / PEAK_FALL_MS) (integer division), so the first drop is at
  exactly PEAK_HOLD_MS and later drops every PEAK_FALL_MS; a large dt can drop several steps in one call. The
  "top >= K" check runs first each render, using the new top.
- A3 (R14) The colour timer accumulates dt; when it is >= CLASSIC_COLOR_MS a new C is picked and
  timer -= CLASSIC_COLOR_MS. The very first render call (whatever is displayed) picks the first C. Picks happen in
  every state (R5), using the Renderer's one generator.
- A4 (R15) Each render: update L (R12) first, then advance hueBase by
  (64.0f + 192.0f * L / LEVEL_MAX) * dt / 1000.0f (float), wrap into [0, 256), then draw using
  hue = ((int)hueBase + i * 32) & 255 (truncation).
- A5 (R16) Pixels over the limit are scaled with integers: sum = r + g + b; if sum > 255, each channel = channel *
  255 / sum.
- A6 (R16) avg += (bassPeak - avg) * min(1.0f, (float)dt / BEAT_AVG_MS). "Time since the last beat" is accumulated
  dt since the last beat (saturating, never wrapping). Note: on the first render dt = 0, so avg stays 0 then.
- A7 (R12, R11, R15) Use signed 32-bit (int32_t) arithmetic for L - fall and for every product (volume *
  LEVEL_MAX, L * 255, FALL_PX_PER_S * 256 * dt); dt is clamped to 1000 before use.
- A8 (R6) Compute in float: db = 20.0f * log10f((float)p / 32767.0f); clamp and round in float or int32_t before
  converting to uint16_t.
- A9 (R10) BREATHE in integers: phase is an integer number of ms; d = phase <= 2000 ? phase : 4000 - phase;
  k = (d * 60 + 1000) / 2000.
- A10 (R9) SCANNER may be computed in float as written; phase is an integer number of ms.
- A11 The constructor sets mode() = MODE_GRADIENT. In R11, in.volume above 127 is treated as 127, and no loop may
  write past out[NUM_LEDS - 1].
- A12 (R11) Once a render observes an overlay expired (in.nowMs - t >= OVERLAY_MS), the overlay is cleared, so it
  cannot reappear when nowMs wraps around 2^32.

## Not determined (tests must not depend on these)

- The exact colours chosen by randomness, and the generator's sequence.
- Rounding differences of +-1 per channel in scaled colours, and +-2 in peakToLevel.
- Output for dt larger than 1000 ms beyond the clamp rule.
- Whether a comet spawned with k=0 uses scale 255/256 or exact colour.
- Performance figures (only: no heap allocation, no double arithmetic; compiled with -Wdouble-promotion -Werror).

## Sketch integration (I1..I9), in DC32_Cnet_Badge.ino

- I1 NUMPIXELS becomes 8 (the sticks are in parallel). The renderer's logical pixel i is written to physical
  pixel NUMPIXELS - 1 - i. The VU constants VU_FALL_MS, VU_COLOR_MS, VU_TOP_DB, VU_RANGE_DB, vuThresholds,
  initVuThresholds, colorPicker, vuLevel, vuColor and updateVuMeter's old body are removed.
- I2 audioLevelReader also computes bassPeak: mono = (L + R) / 2 per stereo frame, a one-pole low-pass
  lp += (mono - lp) / 32 (float or fixed point, state kept across calls), bassPeak = max |lp| in the buffer. Both
  peaks merge into shared variables under audioPeakMux; updateLeds() reads and clears both under the lock.
- I3 updateLeds(now) every LED_FRAME_MS: fills ledfx::Inputs (connected = a2dp_sink.is_connected(), playing =
  isPlaying(), muted, volume = currentVolume()), renders, maps to the NeoPixels, calls show() only if any pixel
  differs from the last frame pushed.
- I4 Fwd and Rwd: a tap (released before LED_HOLD_MS = 800) skips next / previous track on RELEASE; holding for
  LED_HOLD_MS calls renderer.nextMode(now) (Fwd) or prevMode(now) (Rwd) once, and that hold's release does not
  skip. Play, VDn, VUp and Mute keep firing on the press edge as now, and VDn/VUp keep auto-repeat.
- I5 A volume change from VDn/VUp calls renderer.notify(EVENT_VOLUME, now); Mute calls notify(EVENT_MUTE, now).
- I6 The mode is stored with Preferences (namespace "ledfx", key "mode") when changed and loaded in setup() via
  setMode (out of range -> GRADIENT).
- I7 The Renderer is seeded with esp_random().
- I8 The debug line shows the mode instead of `vu:` (e.g. `| led:2`).
- I9 Everything else in the sketch is unchanged.
