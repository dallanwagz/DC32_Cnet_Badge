# Idle animations: specification (D = renderer, Q = protocol v2, J = sketch, K = app and badgectl)

Without music the badge used to show status only: a sweeping blue dot while no phone was connected for audio and
a slow cyan breath while audio was connected but paused. This replaces both with time-driven animations (chases,
sequences, colour cycles) that the person picks, plus a short flash when the audio link comes or goes.
Everything in SPEC.md and SPEC-BLE.md stays true unless a rule here overrides it.

Amended 2026-12-22 by `SPEC-V3.md`: SETTINGS v3 (Q1, J2), palettes in E3..E10, dimming after D5; a v1 write now keeps
the idle fields (E12).

## D. Renderer (led_fx.h / led_fx.cpp)

- D1 New enum `IdleAnim { IDLE_RAINBOW = 0, IDLE_THEATER, IDLE_WIPE, IDLE_LARSON, IDLE_TWINKLE, IDLE_FIRE,
  IDLE_BREATHE, IDLE_COMETS, IDLE_COUNT }` and `const int IDLE_CYCLE = IDLE_COUNT;` (8 = rotate through all).
- D2 Config gains `uint8_t idleAnim` (0..8), `uint8_t idleSpeedX10` (speed multiplier x10), `uint8_t
  idleCycleMin` (minutes per animation while cycling) and `uint8_t idleBrightness` (extra scale for idle frames,
  255 = none). defaultConfig() adds {8, 10, 2, 255}. As in C1, values are used as given, except: idleAnim > 8 is
  treated as 8, idleSpeedX10 of 0 as 1, idleCycleMin of 0 as 1.
- D3 Renderer gains `int idleAnim() const;` = the animation being shown or that would be shown now (0..7; while
  cycling, the current one of the rotation).
- D4 New events `EVENT_LINK_UP = 4`, `EVENT_LINK_DOWN = 5`. They are not notified from outside: the renderer
  raises them itself when `in.connected` changes between two renders (never on the first render). They use a
  separate slot from R11's overlay, last LINK_FLASH_MS = 1000 ms (expiry observed on every render, like A12), and
  a newer one replaces an older one.
- D5 Precedence (replaces R8 and C4; first match wins; 2026-12-26: the pictures of SPEC-PADS PF8 come before all of these):
  1. EVENT_BONDED overlay active -> every pixel (0, 120, 0).
  2. Pairing open -> PAIRING (C4 0b).
  3. Link flash active -> LINK_UP: every pixel (0, 90, 90); LINK_DOWN: every pixel (0, 0, 120).
  4. R11 overlay active (volume, mute, mode) -> as R11. (Overlays now show while disconnected too.)
  5. connected && muted -> MUTED (R11/drawMuted unchanged).
  6. !connected || !playing -> IDLE (D6..D9).
  7. Otherwise the music mode (R13..R16).
  SCANNER (R9) and BREATHE (R10) are no longer drawn; their phase accumulators may be removed.
- D6 Idle time base: `idleMs` accumulates `dt * effSpeedX10 / 10` (integer, with a remainder carried so speed
  scaling loses no time) on every render, whichever picture is shown. All animation phases below derive from
  idleMs, so a higher speed makes every animation proportionally faster. Every animation is a pure function of
  (idleMs, its own state) and renders the same frames for the same calls (R3).
- D7 Cycling (idleAnim == 8): the shown animation is `(cycleMs / (idleCycleMin * 60000)) % IDLE_COUNT`, where
  cycleMs accumulates real dt (not speed-scaled) on every render while the idle picture is shown, and stops while
  music plays. Changing idleAnim to a fixed value and back restarts the rotation at IDLE_RAINBOW.
- D8 The animations (t = idleMs; each pixel's r + g + b <= 255 before brightness, per R1):
  - RAINBOW: pixel i = wheel((t / 16 + i * 32) & 255). One full turn every 4096 ms at speed 1.0.
  - THEATER: pixels with (i + step) % 3 == 0 are lit with wheel((t / 64) & 255), others off; step = (t / 150) % 3.
  - WIPE: colour k = wheel((k * 85 + 21) & 255) for k = 0,1,2,...; pixels fill one at a time from i = 0 every
    150 ms in colour k over the previous colour k - 1 (k = 0 wipes over black); after the 8th pixel the next
    colour starts. So one wipe takes 1200 ms.
  - LARSON: a head moves 0..7..0 with period 1600 ms (triangle, rounded to the nearest pixel); head pixel in
    colour wheel((t / 40) & 255), the two pixels behind it (in the direction it came from) at 1/4 and 1/16.
  - TWINKLE: every 120 ms one random pixel starts a twinkle in a random wheel colour; a twinkle rises linearly to
    full over 300 ms and falls to off over 600 ms; pixels show their own twinkle only. Randomness from the
    renderer's xorshift (R3).
  - FIRE: every 60 ms each pixel picks a new random heat h in 64..255 and eases toward it (half the distance each
    60 ms step); colour = (h, h * h / 512, 0) limited per R1 with A5's integer scaling (warm reds/oranges).
  - BREATHE: every pixel the same colour wheel((t / 64) & 255) scaled by k, where k follows a triangle 16..255..16
    with period 3000 ms.
  - COMETS: a comet starts at pixel 0 every 700 ms in a random wheel colour and moves up at 10 px/s with a
    3-pixel tail (full, 1/2, 1/4, 1/8) and dies past the top; at most 4; overlapping pixels take the per-channel
    max, then A5 limiting.
- D9 After the idle frame is drawn, each channel = channel * idleBrightness / 255 (integer), then C2's brightness
  applies as for every frame. Neither applies to the bonded, pairing or link-flash pictures beyond C2.
- D10 R3 (determinism), R4 (wrap invariance), R1 (pixel sum), R2 (writes every pixel) hold for every animation,
  speed, cycle setting and brightness.

## Q. Protocol v2 (SPEC-BLE.md P, amended)

- Q1 PROTO_VERSION = 2. SETTINGS is 20 bytes: bytes 0..15 as P4 (byte 0 = 2), then:

  | byte | field | min | max | default | meaning |
  |---|---|---|---|---|---|
  | 16 | idleAnim | 0 | 8 | 8 | 0..7 one animation (D1 order), 8 = cycle through all |
  | 17 | idleSpeedX10 | 2 | 40 | 10 | idle animation speed x10 (0.2x .. 4.0x) |
  | 18 | idleCycleMin | 1 | 60 | 2 | minutes per animation while cycling |
  | 19 | idleBrightness | 8 | 255 | 255 | extra scale for idle frames |

  Decoding: length 20 with byte 0 = 2 -> OK, clamping every field to its limits (mode > 3 -> 0 as before;
  idleAnim > 8 -> 8). Length 16 with byte 0 = 1 -> OK as a v1 value: bytes 1..15 as P4, idle fields = defaults
  (so the badge accepts its own stored v1 settings and writes from an old app). Any other length -> BAD_LENGTH;
  length 20 with byte 0 != 2, or length 16 with byte 0 != 1 -> BAD_VERSION. encodeSettings always writes 20 bytes
  with byte 0 = 2.
- Q2 STATUS is 10 bytes: P3's 8 bytes with byte 0 = 2, then `[8] number of idle animations = 8`, `[9] the idle
  animation showing now (Renderer::idleAnim(), 0..7)`.
- Q3 toRendererConfig copies idleAnim, idleSpeedX10, idleCycleMin and idleBrightness across.
- Q4 Test vectors (hex):
  - W1 encode(defaults) = `02 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF`
  - W2 decode(V1 of P7, the 16-byte v1 defaults) = OK and equals defaults(); decode(W1) = defaults().
  - W3 decode(`02 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00`) = OK, and encoding the result gives
    `02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08`
  - W4 decode of 19 bytes (W1 without its last byte) = BAD_LENGTH; 21 bytes = BAD_LENGTH; W1 with byte 0 = 01 =
    BAD_VERSION; V1 with byte 0 = 02 = BAD_VERSION.
  - W5 encodeStatus(mode 2, connected 1, playing 0, muted 1, volume 127, secondsLeft 60, idle 5) =
    `02 02 01 00 01 7F 3C 04 08 05`

## J. Sketch (DC32_Cnet_Badge.ino)

- J1 Holding Fwd/Rwd (LED_HOLD_MS) while the idle picture is showing (!connected || !playing) steps the idle
  animation instead of the music mode: Fwd 0 -> 1 -> ... -> 7 -> 8 (cycle) -> 0, Rwd the other way. It is a
  settings change (saved like a mode change, I16). While music plays it changes the music mode as before.
- J2 Settings are stored as the 20-byte v2 value; a stored 16-byte v1 value still loads (Q1).
- J3 STATUS carries the Q2 bytes; the SETTINGS characteristic is 20 bytes.

## K. App and badgectl

- K1 (screen layout replaced by SPEC-APP.md U2, 2026-12-22) The Flutter app's protocol.dart implements Q1..Q4 (and keeps passing the P7 vectors that still apply: V4;
  V1/V2 now decode as v1 input). The Lights tab gets an "When no music is playing" section: animation cards
  (Rainbow, Theater chase, Color wipe, Scanner, Twinkle, Fire, Breathe, Comets, Cycle all) and sliders for idle
  speed (shown as 0.2x..4.0x), minutes per animation (enabled only for Cycle all) and idle brightness. The header
  shows which idle animation is on now (STATUS[9]) when no music is playing.
- K2 badgectl implements Q1..Q4: `badgectl.py idle twinkle|...|cycle`, and `set idleSpeedX10=20` etc. work;
  `status` prints the idle animation.

## Amendments after review (E1..E12; GPT-6 review, 2026-12-22; these override anything above that disagrees)

- E1 Idle randomness uses its own xorshift32 generator, seeded like R3's (`seed == 0 ? 1 : seed`); the music
  generator stays exclusive to CLASSIC and music COMET (so music colours do not change). This amends R3/A3's single
  generator. Drawing consumes no randomness.
- E2 Clocks: idleMs, its speed remainder and cycleMs start at 0 and do not wrap in practice (uint64 or equivalent).
  Every render, with R5's clamped dt: `u = remainder + dt * effSpeedX10; idleMs += u / 10; remainder = u % 10`
  (remainder kept across speed changes). All idle animations advance on every render, shown or not, whatever the
  selection. Idle events scheduled at times in `(oldIdleMs, newIdleMs]` are processed in ascending time order; at
  equal times TWINKLE, then FIRE, then COMETS. No event at time 0.
- E3 Integer rules for D8: all divisions floor non-negative integers; scaling a colour by `a/b` is
  `channel * a / b` per channel; no rounding tolerance (overrides SPEC.md's "not determined" for idle frames).
  Changing the selection does not reset animation state.
- E4 WIPE: `q = t / 150; k = q / 8; n = q % 8 + 1; C(k) = wheel((85 * (k % 256) + 21) % 256)`. Pixels i < n show
  C(k); the others show black when k = 0, else C(k - 1).
- E5 LARSON: `p = t % 1600; d = min(p, 1600 - p); head = (7 * d + 400) / 800`; dir = +1 when p <= 800, else -1
  (p = 0 counts as +1). Head = wheel((t / 40) & 255); pixel head - dir at 1/4 and head - 2*dir at 1/16 (skip
  pixels outside 0..7); all else black.
- E6 TWINKLE: all pixels start inactive. At t = 120, 240, ...: pixel = byte % 8, colour = wheel(byte) (two idle RNG
  bytes, pixel first); it replaces that pixel's twinkle and its start time (the scheduled time). For age a: scale
  a/300 when a < 300, (900 - a)/600 when 300 <= a < 900, black after.
- E7 FIRE: every pixel starts at heat H = 64. At t = 60, 120, ...: for pixels 0..7 in order, target T = 64 + byte %
  192, `H = (H + T) / 2`. Held between steps (no interpolation). Pixel = (H, H * H / 512, 0), then A5 limiting.
- E8 BREATHE: `p = t % 3000; d = min(p, 3000 - p); k = 16 + (239 * d + 750) / 1500`; pixel = wheel((t / 64) & 255)
  scaled k/255.
- E9 COMETS: none at start. At t = 700, 1400, ...: expire comets with age >= 1100 first, then spawn with colour
  wheel(byte) in the lowest free of 4 slots, or replace the oldest (ties: lowest slot). Age a = t - born; head =
  a / 100; draw head - j for j = 0..3 scaled 1/(1 << j) (skip out of range), merge by per-channel max, then A5.
- E10 Cycling: after link transitions and overlay expiry are processed, the D5 branch is chosen; cycleMs += the
  render's clamped dt only when that branch is IDLE and the effective idleAnim is 8. The shown animation is then
  `(cycleMs / (effCycleMin * 60000)) % 8`. setConfig changing the effective idleAnim from a fixed value to 8 resets
  cycleMs to 0 (C1's only reset exception); other changes keep state. idleAnim() returns the animation chosen by
  the most recent render (RAINBOW before the first render).
- E11 Link flash: the first render only records `connected`; each later change starts (or replaces) the flash at
  that render's nowMs, before the D5 choice. Active while `nowMs - start < LINK_FLASH_MS` (unsigned); expiry is
  observed on every render, even when hidden; hiding neither pauses nor queues it. notify(EVENT_LINK_UP/DOWN) from
  outside is ignored. The R11 overlay slot (and EVENT_BONDED, B8) stays separate and keeps timing while hidden.
  R9, R10, A9, A10 no longer describe a shown picture; tests that expected SCANNER/BREATHE are amended to IDLE.
- E12 Q1/J storage: SETTINGS reads and saves are always 20-byte v2. BLE writes and stored values accept exactly 16
  (v1) or 20 (v2) bytes; the real length is carried to the decoder (never pad v1 to 20). A v1 write resets the idle
  fields to their defaults. Old apps can still write, but may reject the 20-byte SETTINGS / 10-byte STATUS reads.
  encodeSettings always writes version 2 (overrides B1). J1: the Fwd/Rwd hold picks idle vs music by
  `!connected || !playing` only (not by what is shown), and an idle change raises no EVENT_MODE overlay.
