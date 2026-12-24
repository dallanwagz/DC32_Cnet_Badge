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

# Band analysis and band modes (rules F1..F12, M1..M9), added 2026-12-22

Seven music modes instead of four. Three of them use a real spectrum of the decoded audio: eight logarithmic bands,
one per pixel. The analysis is a pure C++11 module, `audio_bands.h` + `audio_bands.cpp` (only <stdint.h> and
<string.h>), in the sketch folder. It runs in the A2DP data callback, so it does no allocation, no float
arithmetic, no locking and a bounded amount of work per audio frame.

## F. Band analysis

Interface (exact):

```cpp
namespace bands {
const int NUM_BANDS = 8;
const uint32_t STALE_MS = 100;

// True power-of-two FFT analysis of interleaved 16-bit stereo. About 2.6 KB, fixed size.
class Analyzer {
public:
  Analyzer();                            // same as reset(44100)
  void reset(uint32_t sampleRate);       // forget all audio and levels; 0 means 44100
  uint32_t sampleRate() const;
  // Feeds `frames` stereo frames. Returns how many ticks (F5) completed. If > 0, out[i] is the highest level
  // of band i over those ticks; if 0, out is not written.
  int process(const int16_t *stereo, uint32_t frames, uint8_t out[NUM_BANDS]);
  int32_t reference() const;             // R of F8
  uint16_t edgeBin(int i) const;         // K[i] of F4, i = 0..NUM_BANDS
};

// loop() side: turns "a new result, sometimes" into a value for every LED frame (F10)
class Hold {
public:
  Hold();
  void update(bool fresh, const uint8_t in[NUM_BANDS], uint32_t nowMs, uint8_t out[NUM_BANDS]);
};
}
```

- F1 Input is mono m = (L + R) >> 1 (arithmetic shift, int32). All state is integer. Results do not depend on how
  the stream is cut into process() calls, except for which ticks are merged into one return value.
- F2 Two paths share one transform of N = 256 points. The HIGH path is m itself, in consecutive blocks of 256
  frames (no overlap). The LOW path is m low-passed and decimated by D, analysed over the latest 256 decimated
  samples every 128 of them (50 % overlap; samples before the reset count as 0). D = 8 for rates >= 40000, 4 for
  rates >= 24000, else 2. A single short transform cannot separate 60 Hz from 116 Hz, and a long one costs more RAM.
- F3 The decimator is a third-order CIC: three integrators per frame, three combs every D frames, uint32 modular
  arithmetic, output >> (3 * log2 D) (so 9, 6 or 3) with rounding half up.
- F4 Band edges in Hz: EDGE = 60, 116, 226, 438, 849, 1645, 3191, 6188, 12000 (ratio about 1.94). Band i is
  EDGE[i]..EDGE[i+1]; band 0 is the bass and belongs to the bottom pixel. Bands 0..4 come from LOW, 5..7 from HIGH.
  The bin of an edge is K = (EDGE * 256 * d + fs / 2) / fs (integer), with d = D for LOW and 1 for HIGH, at most
  128. Band i sums bins K(EDGE[i]) .. K(EDGE[i+1]) - 1 of its own path. edgeBin(i) gives K(EDGE[i]) in the path of
  band i, and edgeBin(8) gives K(EDGE[8]) in HIGH. Above the Nyquist frequency a band is cut short.
- F5 A tick happens every 128 * D frames (23.2 ms at 44.1 kHz, 21.3 ms at 48 kHz, 16 ms at 32 and 16 kHz). Each tick
  uses one LOW transform and the mean power of the D / 2 HIGH blocks since the last tick.
- F6 Transform. S[n] = round(32767 * sin(2 pi n / 256)); window w[n] = (32767 - S[(n + 64) & 255]) >> 1 (Hann).
  Input is (x[n] * w[n]) >> 11, that is 4 extra fraction bits. The 256 real points go through a 128-point complex
  radix-2 FFT and a split step computed only for the bins that are summed. Twiddle products are int64 with rounding,
  >> 15; no per-stage scaling (|X| < 2^27). Power is |X|^2 in uint64.
- F7 lg(E) = 256 * n + the 8 bits below the top bit, n = floor(log2 E); lg(0) = 0. One unit is 3.01 / 256 dB. (The
  linear interpolation is at most 0.26 dB low.) A full-scale sine inside a band gives E = 6144 * 32767^2 * 2^8,
  so lg is about 12950.
- F8 Level per tick, in this order:
  1. v[i] = lg(E[i]) + TILT[i] if E[i] > 0, else 0. TILT = 0, 64, 256, 512, 832, 1024, 1280, 1600 (0 to +18.8 dB:
     music has much less energy in the treble).
  2. The reference R falls by 256 per second (3 dB/s): acc += 128 * D * 256; R -= acc / fs; acc %= fs.
  3. R = max(R, v[0..7], REF_MIN), REF_MIN = 8960 (about -47 dBFS). After reset R = REF_MIN and acc = 0.
  4. level[i] = clamp((v[i] - (R - RANGE)) * 255 / RANGE, 0, 255), RANGE = 2560 (30 dB).
  So the loudest band is 255 at once whatever the phone's volume (attack is immediate), quieter passages come back up
  at 3 dB/s, and silence or noise below REF_MIN - RANGE (-77 dBFS) is 0.
- F9 The per-band attack is immediate and the decay belongs to the renderer (M2), which runs at the LED rate.
- F10 Hold: a fresh result is copied to out and remembered with nowMs. Otherwise out is the remembered value while
  nowMs - t < STALE_MS (uint32 difference), then 0; once stale it is forgotten, so it cannot come back on a wrap.
  Before the first result out is 0.
- F11 Cost bound: any 128 * D frames cost at most D / 2 + 1 transforms, and a call costs at most one transform per
  128 frames, plus one. No division except in F8.
- F12 Accuracy the tests may assert: a sine at the geometric centre of band i, peak 1000..32767, at 44.1 and 48 kHz,
  gives level 255 in band i and less in every other band from the second tick on.

## M. Renderer

- M1 `Inputs` gains `uint8_t bands[NUM_LEDS]`, 0..255, default 0, band 0 = bass. `Mode` becomes GRADIENT 0,
  CLASSIC 1, RAINBOW 2, COMET 3, SPECTRUM 4, PULSE 5, MIRROR 6 (MODE_COUNT = 7). New function
  `bool modeUsesBands(int mode)`: true for 4, 5, 6 only.
- M2 Smoothed bands: B[i] starts at 0. Each render T = bands[i] * LEVEL_MAX / 255; B[i] follows T exactly as L
  follows its target in R12 (rise at once, fall at cfg.fallPxPerS * 256 * dt / 1000), so the fall-speed setting
  applies. B updates in every state (R5).
- M3 SPECTRUM. Pixel i shows band i. Colour C = wheel(24 * i) (red at the bottom, through yellow and green, to blue).
  f = B[i] / 8 (0..256). w = max(0, f - 192). Each channel c = (C * (128 - w) + 85 * w) / 128 (hot bands go half way
  to white), then c * g / 256 with g = f * f / 256.
- M4 The beat of R16 step 1 also drives the pulse: P = LEVEL_MAX and hueStep = (hueStep + 43) & 255 on a beat, else
  P = max(0, P - LEVEL_MAX * dt / PULSE_MS), PULSE_MS = 350. P and hueStep start at 0 and update in every state.
- M5 PULSE (bass pulse). All 8 pixels are the same colour. bass = max(B[0], B[1]); e = max(P, bass / 2);
  k = 12 + 244 * (e * e / LEVEL_MAX) / LEVEL_MAX (12..256). treble = max(B[5], B[6], B[7]).
  hue = (hueStep + treble * 32 / LEVEL_MAX) & 255. Pixel = wheel(hue) * k / 256.
- M6 MIRROR (centre-out). Pair j = 0..3 is pixels 3 - j and 4 + j, always equal. H = max(B[0], B[1], B[2]) / 2
  (0..1024). cover = clamp(H - 256 * j, 0, 256). hue = (drift + j * 20 + max(B[3], B[4]) * 40 / LEVEL_MAX) & 255.
  If cover > 0 the pair is wheel(hue) * cover / 256. Else with s = max(B[6], B[7]) it is
  (32, 32, 48) * s / LEVEL_MAX: treble glitter outside the bar. drift = driftMs / 50, driftMs advances by dt modulo
  12800 and starts at 0, in every state.
- M7 R1 holds in every mode and state: each formula scales a colour whose sum is at most 255 by at most 1 with floors.
- M8 The new modes use no random numbers, so the generator's sequence for existing modes does not change. All
  arithmetic is int32.
- M9 The mode overlay (R11) shows mode + 1 pixels; NUM_LEDS = 8 is therefore the most modes this overlay can show.

## Protocol (mode count only; still protocol version 2, same lengths)

- Settings byte 1 (mode) is valid 0..6; above 6 becomes 0. STATUS byte 1 likewise; STATUS byte 7 is 7. This amends P3,
  P4, B1, Q1 and Q2 in SPEC-BLE.md and SPEC-IDLE.md.
- X1 encodeStatus(mode 2, connected 1, playing 0, muted 1, volume 127, secondsLeft 60, idle 5) =
  `02 02 01 00 01 7F 3C 07 08 05` (replaces W5 for encoding; W5 still decodes, as a badge with 4 modes).
- X2 decode(W1 with byte 1 = `06`) = OK with mode 6, and it encodes back to the same bytes; with byte 1 = `07` the mode
  is 0.
- An app or tool talking to older firmware must offer only the first STATUS[7] modes; older firmware turns an unknown
  mode into 0.

## Sketch integration (I20..I24)

- I20 The callback analyses audio only while `bandsWanted` (atomic, written by loop() every LED frame) is true:
  modeUsesBands(mode) and connected and playing and not muted. When it turns true, or a2dp_sink.sample_rate()
  changes, the analyser is reset first.
- I21 A result is merged into shared variables under audioPeakMux (per-band maximum if loop() has not taken the last
  one, else a copy) with a fresh flag. updateLeds() takes both under the lock and runs Hold. The lock is never held
  during analysis.
- I22 The debug line gains `cb:<us>us/<bytes>B x<n> bands:<0|1>`: the longest audioLevelReader() call in microseconds,
  the largest call in bytes and the number of calls since the last line, and whether analysis is on.
- I23 The old "mode" key migration keeps its own limit of 3: those badges had four modes.
- I24 The callback runs before the library queues the audio for I2S, so its time adds to audio latency. Budget: under
  2 ms per call and under 10 % of the time the call's audio lasts.

## Amendments after review (2026-12-22, GPT-6 Astra; these override anything above that disagrees)

- Y1 (F3) The last comb result is reinterpreted as a signed 32-bit two's-complement number before scaling:
  out = (int32(y) + 2^(s-1)) >> s, s = 3 * log2 D, arithmetic shift, stored as int16. The combs run right after the
  integrators of every D-th frame, so the first output comes after D frames.
- Y2 (F6) Exact transform arithmetic. A complex twiddle product rounds once, after the sum, in int64:
  mul(a, c, b, s) = (a * c + b * s + 2^14) >> 15 (arithmetic shift). Butterfly with W = c - i s:
  tr = mul(re, c, im, s), ti = mul(im, c, re, -s). Split, with m = 128 - k: er = (re[k] + re[m]) >> 1,
  ei = (im[k] - im[m]) >> 1, or = (im[k] + im[m]) >> 1, oi = (re[m] - re[k]) >> 1; X = (er + mul(or, c, oi, s),
  ei + mul(oi, c, or, -s)). Tests compare levels with a tolerance of 2, not bit for bit.
- Y3 (I20, I21) A boolean is not enough: with no audio callbacks during a pause, loop() can turn analysis off and on
  again unseen and the old track's audio would stay in the analyser. Instead loop() publishes an atomic session
  number: 0 = off, and every off-to-on change takes a new non-zero number. The callback resets the analyser when the
  session or the sample rate differs from the last one it used, and tags its result with the session. updateLeds()
  discards a result with another tag and calls `Hold::clear()` (new: back to the state of a new Hold) when a
  session starts.
- Y4 (protocol) Apps and tools from before this change clamp the mode they read to 0..3 and write whole settings
  values, so an old app that changes any setting on a badge in mode 4..6 also sets mode 0. Harmless but surprising:
  ship the app and the firmware together (the app bundles the firmware anyway). badgectl must be updated too.
- Y5 (F11) The bound per call is ceil(frames / 256) + ceil(frames / (128 * D)) transforms. The worst short call does
  two (a HIGH block and a tick ending on the same frame).
- Y6 (F8, F12) F12 holds from a fresh reset with a constant-amplitude sine that is the same in both channels. "The
  loudest band is 255 at once" (F8) holds whenever its power reaches the reference; after a drop in volume the
  reference first has to fall, at 3 dB/s.
- Y7 (I24) The 10 % budget is an average over calls lasting a tick or more; a short call that ends a tick is only held to
  the 2 ms limit.
- Y8 (protocol) badgectl from before this change also fails on `status` with mode 4..6 (its name list has four entries).
  From now on an unknown mode number must print as `?`.
- Y9 (F6, F8) The transform's own rounding noise is about -93 dBFS. Only a steady full-scale DC input makes it visible (at
  most 40 of 255 in band 7, because of the treble tilt); decoded music has no DC. DC up to 8000 shows 0 everywhere.
- Y10 (F11, I24) Estimated cost at 44.1 kHz, from the instruction counts of the compiled ESP32 code (core 2.0.12, -Os):
  a transform is about 32 k instructions, a summed bin about 115, a frame about 31. The times assume 240 MHz and 1.0 to
  1.5 cycles per instruction. They are estimates, NOT measurements, and exclude the older peak/bass loop, which `cb:` includes.

  | call | audio | most transforms | instructions | time | share of the audio time |
  |---|---|---|---|---|---|
  | 2048 B (512 frames) | 11.6 ms | 3 | 134 k worst, 114 k mean | 0.6 to 0.8 ms worst | 4 to 6 % mean |
  | 4096 B (1024 frames) | 23.2 ms | 5 | 228 k | 0.95 to 1.4 ms | 4 to 6 % |
  | any size, analysis off | | 0 | 0 | 0 | 0 |

  Host comparison (`bench_bands.cpp`): this module costs about the same as a Goertzel bank with one 43 Hz wide bin per
  band, which misses most of the spectrum, and far less than one that covers every bin.
- Y11 (replaces Y3; from the review of the pull request) loop() cannot see every restart: a same-rate suspend and restart
  while the phone still reports "playing", or one that fits between two LED frames, would keep the old windows,
  filter state and reference, and hide a quieter restart until the reference had fallen. So there are two atomics.
  `bandsWanted` (I20) is written by loop() only. `bandsGeneration` is raised by loop() just before bandsWanted turns true,
  and by the A2DP audio-state and connection-state callbacks on every change. The data callback reads bandsWanted, then
  the generation, and calls `Analyzer::sync(generation, rate)`, which resets when either differs from the last sync.
  Results carry their generation. `Hold::update(fresh, tag, generation, in, nowMs, out)` forgets its value when the
  generation changes and ignores a result whose tag is not the current generation. The library delivers state changes
  through a queue, so a reset can come slightly after the first audio of the new stream; that audio is then dropped from
  the analysis, never from playback.
- Y12 (app) The mode cards are the first min(STATUS[7], known names) modes, or the first four while no STATUS has been read.

## Amendments after the first hardware pass (2026-12-22, firmware build 8; these override anything above that disagrees)

Measured on the badge, 44.1 kHz, 4096-byte calls, app connected, about a minute: the longest call per half second averaged
2448 us and peaked at 3606 us in SPECTRUM, against 345 us and 1220 us in GRADIENT. The budget of I24 was broken.

- Y13 (replaces the times of Y10) Why the estimate was wrong. `esp32_cost.sh` now runs the compiled ESP32 code in an instruction
  simulator (`xtensa_cost.py`) whose results equal the host's.
  - The instruction count was nearly right: 241.5 k simulated against 228 k estimated. 64-bit products, the per-sample
    decimation and -Os were all in it. The code uses no floating point and takes the lock only after the analysis.
  - Pipeline waits (loads, products, taken branches) make it 1.10 to 1.29 cycles per instruction: 1.11 to 1.30 ms. Y10 had
    allowed for that too, as 0.95 to 1.4 ms.
  - Y10 left out the peak/bass loop: another 0.10 to 0.14 ms.
  - The rest, 1.0 to 1.2 ms on average, is not in the instruction stream. The badge reports elapsed time, and the longest of
    about 21 calls, not CPU time: the Bluetooth controller, interrupts and the stack share core 0 and pre-empt the callback,
    and code runs from flash through a cache they also use (the analysis touches 55 lines of 32 bytes). The level loop
    shows the same thing without any analysis: 0.10 to 0.14 ms simulated, 0.345 ms measured. How it divides
    between pre-emption and cache misses CANNOT be told from these figures.
  - So the mistake was to treat a CPU-time estimate as the elapsed worst case. A longer call is also exposed to more
    pre-emption, so the cure is a short callback, not a slightly faster one.
- Y14 (replaces "It runs in the A2DP data callback", F2's buffering, I20's and I21's hand-off) The callback only stores mono samples.
  `bands::BlockQueue` is a single-producer, single-consumer ring of 16 blocks of 256 mono frames (8.3 KB; 15 can wait, 87 ms
  at 44.1 kHz), each tagged with generation and sample rate:
  - `push(stereo, frames, generation, rate)` (Bluetooth task) fills blocks and publishes full ones. If the generation or
    rate differs from the block being filled, that part block is discarded and the block starts again. If no block is
    free, the block just filled is discarded and counted in `dropped()`; it never waits and never overwrites a waiting block.
  - `front()` / `pop()` / `waiting()` (loop() only) read the oldest full block. No lock: head and tail are atomics.
  - `Analyzer::analyse(mono, out)` replaces `process()`: it takes exactly one block, returns true if a tick completed and
    only then writes out. A tick is still every 128 * D frames, which is always a whole number of blocks.
  - Each pass of loop() discards waiting blocks that are not of the current generation (or all, if bandsWanted is false),
    then analyses at most ONE block. Ticks not yet shown are merged by maximum within a generation, as in I21, but in
    variables only loop() uses. A result can so arrive a few ms later, one LED frame at the most in normal running.
  - Lost blocks leave a splice in the audio, which can show as one short flash. Playback is never affected.
- Y15 (replaces F6's and Y2's arithmetic) 32-bit products. The input is (x[n] * w[n]) >> 7, that is 8 extra fraction bits
  (|X| < 2^29.5). The first two stages are one radix-4 pass without products; later stages skip the product for W = 1. A
  twiddle product is (hi(a * c') + hi(b * s')) << 1, with c' = c << 16 and hi the upper 32 bits of the signed 64-bit product.
  Bins are shifted right by 4 before squaring, so E keeps the scale of F7. The levels stay within 2 of the double-precision
  model at every rate, as before.
- Y16 (replaces F11 and Y5) analyse() costs at most two transforms (the HIGH block, and the LOW one when a tick ends).
  push() costs a fixed amount per frame plus a fixed amount per block, and does no transform.
- Y17 (replaces I22) The debug line gains, since the last line:
  `cb:<max>/<avg>us/<bytes>B x<n> bands:<0|1> an:<max>/<avg>us x<blocks> q:<most waiting> drop:<blocks>`. cb is the whole
  audioLevelReader() call up to the hand-off; an is analyse() alone, one block, on loop()'s core. All are elapsed times. The
  average is what separates cost from pre-emption: compare cb's average with the simulated time.
- Y18 (replaces I24 and Y7) Budget: the longest callback of 4096 bytes takes at most 1.5 ms on the badge with the analysis on.

  Simulated cost of a 4096-byte call at 44.1 kHz (random audio, -Os, 240 MHz; exact instruction counts; the range comes from
  assumed pipeline penalties, 1 to 2 cycles for a load or product used at once and 2 to 4 for a taken branch, as no
  official figures were found; no cache misses, interrupts or other tasks):

  | | instructions | time |
  |---|---|---|
  | build 8: level loop + process() | 19.5 k + 241.5 k | 1.21 to 1.43 ms, in the callback |
  | now, in the callback: level loop + push() | 19.5 k + 10.5 k | 0.15 to 0.20 ms |
  | now, in loop(): analyse(), three blocks in four | 25.8 k | 0.12 to 0.14 ms |
  | now, in loop(): analyse(), the block that ends a tick | 49.7 k | 0.23 to 0.26 ms |

  Expected on the badge, NOT measured: cb's longest call per half second 0.4 to 0.55 ms on average (GRADIENT's 0.345 ms
  plus push() stretched by the same factor), with rare peaks near GRADIENT's own 1.2 ms plus 0.2 ms. Those peaks are
  pre-emption, so this change cannot lower them.
