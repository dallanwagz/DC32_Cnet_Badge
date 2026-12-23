# Settings v3: specification (V = protocol, H = palette and beat flash, Z = dim when idle, B3 = sketch, A3 = app and tools, VV = vectors)

2026-12-22. Three lighting features the app design already shows: a colour palette of the person's own, a flash on every
kick, and lights that dim by themselves when nothing happens. SPEC.md, SPEC-BLE.md, SPEC-IDLE.md and SPEC-PLAYER.md stay
true unless a rule here overrides them. STATUS, PADS, INFO, the OTA characteristics, the player characteristics' layouts
and the mode numbers do not change.

Amended 2026-12-22 by `SPEC-PADS.md`: SETTINGS v4 (48 bytes) replaces VV1 as the encoding of the defaults, a third stored blob (B32, VA8), and PLAYER
has an eleventh byte (VA12).

## V. Protocol v3

- V1 PROTO_VERSION = 3. SETTINGS is 36 bytes: bytes 1..19 as in v2 (Q1), byte 0 = 3, then:

  | byte | field | min | max | default | meaning |
  |---|---|---|---|---|---|
  | 20 | paletteStops | 0 | 4 | 0 | stops in use; 0 = every mode keeps its built-in colours |
  | 21..32 | palette[4] | 0 | 255 | `3A 1F FF`, `C8 1F E0`, `FF 2E 88`, `FF 9A 2E` | r, g, b of stops 0..3 |
  | 33 | beatFlash | 0 | 1 | 0 | 1 = flash on the beat (H9) |
  | 34 | dimAfterMin | 0 | 240 | 0 | minutes without music or touch before the idle lights dim; 0 = never |
  | 35 | dimLevel | 0 | 255 | 32 | how bright they stay, of 255; 0 = off |

  Out of range values are clamped (P4). Stops at or above paletteStops are stored and returned but not drawn. The
  defaults leave every picture exactly as it was before v3.
- V2 Valid values are 36 bytes with byte 0 = 3, 20 bytes with byte 0 = 2, and 16 bytes with byte 0 = 1. Any other length
  is BAD_LENGTH; another version for that length is BAD_VERSION. encodeSettings always writes 36 bytes, byte 0 = 3.
- V3 **A value only changes the fields it carries.** `mergeSettings(data, len, base, out)` decodes on top of `base`: a v2
  value leaves the v3 fields as they are, a v1 value leaves the idle and the v3 fields as they are. BLE writes merge onto
  the live settings. This replaces E12's "a v1 write resets the idle fields". `decodeSettings` is mergeSettings with
  base = defaults(), as before.
- V4 A client reads SETTINGS before it writes, and writes in the version it read: a badge with v2 firmware drops a
  36-byte write. So a new app keeps working on a badge that has not been updated yet, which is every badge at first.
- V5 A v2 app cannot read a 36-byte SETTINGS (as in E12: update the app; the app carries the firmware). Its writes work.
- V6 SETTINGS no longer fits one packet at the smallest MTU (23). Reads and writes then use the standard long read and
  long write; the badge's library assembles both, and `onWrite` runs once, with the whole value.
- V7 STATUS stays exactly Q2, with byte 0 = 2. It is the version of STATUS, no longer of SETTINGS.
- V8 Capability bits (extends N3): 5 palette, 6 beat flash, 7 dim when idle. This firmware reports `0x000000FF`. A
  client shows each control only when its bit is set.

## H. Palette and beat flash (renderer)

- H1 Config gains, at its end, `uint8_t paletteStops; Rgb palette[4]; uint8_t beatFlash; uint8_t dimAfterMin; uint8_t
  dimLevel`, with V1's defaults. As in B5 values are stored as given; paletteStops above 4 counts as 4 where it is used.
- H2 Two lookups, with n = paletteStops, pos 0..255, per channel, floor division, then A5's limit on the result:
  - **line** (first stop at 0, last stop at 255): n = 1 gives stop 0. Else x = pos * (n - 1), k = x / 255, f = x % 255;
    f = 0 gives stop k, else (S[k] * (255 - f) + S[k + 1] * f) / 255.
  - **loop** (the last stop blends back into the first, so a turning hue has no jump): x = pos * n, k = x / 256,
    f = x % 256; (S[k] * (256 - f) + S[(k + 1) % n] * f) / 256.
- H3 R1 holds in every state: a looked-up colour has r + g + b <= 255 before anything scales or blends it. A stop
  such as white (255, 255, 255) is therefore shown as (85, 85, 85).
- H4 With n = 0 every formula below is the old one, bit for bit. With n > 0, where C is the old colour:

  | picture | old colour | with a palette |
  |---|---|---|
  | GRADIENT | P[i] | line(i * 255 / 7): the palette lies along the meter |
  | CLASSIC | wheel(random byte) | loop(the same byte) |
  | RAINBOW | wheel(hue) | loop(hue) |
  | COMET | wheel(random byte) | loop(the same byte) |
  | SPECTRUM | wheel(24 * i) | line(i * 255 / 7), then M3's mix towards white |
  | PULSE | wheel(hue) | loop(hue) |
  | MIRROR | wheel(hue) | loop(hue) |
  | idle RAINBOW, THEATER, LARSON, BREATHE | wheel(x) | loop(x) |
  | idle TWINKLE, COMETS | wheel(random byte) | loop(the same byte) |
  | idle WIPE | C(k) = wheel(85 * k + 21) | C(k) = stop k % n (after A5); with n = 1, black when k is odd |
  | idle FIRE | (H, H * H / 512, 0) | line((H - 64) * 255 / 191) * H / 255 |

- H5 Highlights are not colours of the palette and stay: the peak dot of GRADIENT, the white of hot bands in SPECTRUM
  and the treble glitter of MIRROR.
- H6 Random colours are kept as their byte and looked up when drawn, so a palette change shows in the next frame, also on
  comets already flying. The number and order of random bytes do not change.
- H7 The pictures that tell something never use the palette: bonded, pairing, link flash, volume, mute and mode
  overlays, MUTED, and the OTA progress.
- H8 setConfig resets no animation state (C1).
- H9 Beat flash. The beat is the one of R16 step 1 (so beatRatioX10 sets what counts). flashMs = 150 (BEAT_FLASH_MS) on a
  beat, else max(0, flashMs - dt); it starts at 0 and updates on every render in every state. When beatFlash is not 0 and
  the music picture is drawn (D5 step 7), after the mode is drawn and before C2's brightness, each flash pixel becomes
  (c * (150 - flashMs) + 85 * flashMs) / 150 per channel: white on the beat, fading into the mode's own picture.
- H10 Flash pixels: the top pixel (7) in GRADIENT, CLASSIC, RAINBOW and SPECTRUM; pixels 0 and 7 in MIRROR, whose tops are
  its two ends (M6's symmetry holds). None in COMET and PULSE, which show every beat already.

## Z. Dim when idle (renderer)

- Z1 quietMs accumulates the clamped dt (R5) on every render where the badge is not playing (`!connected || !playing`),
  saturating at 2^32 - 1, and is 0 on every render where it is. It starts at 0. New method `void Renderer::wake()` sets it
  to 0. It takes no time, so R4 holds, and it changes nothing else.
- Z2 With dimAfterMin = 0 the dim scale is 255. Else, with t = quietMs - dimAfterMin * 60000 (0 if negative) and
  u = min(t, DIM_FADE_MS = 3000), scale = 255 - (255 - dimLevel) * u / 3000. After the fade it stays at dimLevel.
- Z3 In the IDLE picture only, each channel = channel * scale / 255 after D9's idle brightness and before C2's
  brightness. So the dim level is relative to the idle brightness and can never make a light brighter.
- Z4 Display order: D5 is unchanged, and dimming is part of step 6. Everything above it (bonded, pairing, link flash,
  overlays, MUTED) shows at full strength while the badge is dimmed, and does not end the dimming.
- Z5 Waking is immediate, without a fade. It happens on playback, on every debounced pad press, on an accepted SETTINGS
  write and on every valid COMMAND taken from the queue: the same moments as N15, through the same call. The press or
  command also does its normal job. A phone's audio link coming or going does not wake the lights.
- Z6 The sleep timer (N14..N16) ranks above: its scale multiplies the finished frame, so asleep is dark whatever the
  dim level is. The two do not affect each other's clocks. A wake ends both.
- Z7 The idle animation goes on underneath at its normal speed, dimmed or off; STATUS keeps reporting it.
- Z8 Turning the feature on or changing its values is a SETTINGS write, so it starts a new quiet time.

## B3. Sketch

- B31 The SETTINGS callback accepts 16, 20 and 36 bytes and carries the real length to loop(), which merges (V3).
- B32 Storage keeps a rolled-back firmware (SPEC-OTA) working: key "settings" stays the 20-byte v2 value, which build 6
  and later can read, and the new key "settings3" holds the 36-byte v3 value. Loading: start from the defaults, merge
  "settings3" if it is valid, then "settings" if it is valid. So after a rollback, changes and a new update, the common
  fields are the newest ones and the v3 fields are still there. Each key is valid by itself, so a power cut between the
  two writes loses nothing older. With neither key valid, I16's fallback applies.
  `encodeSettingsV2` writes the v2 value; `loadStored` is the pure function that does the merging.
- B33 One function wakes both the sleep timer and the renderer, in the places where N15 woke the timer.
- B34 Reset (0x01) restores the v3 defaults too.

## A3. App and badgectl

- A31 Capabilities hide what a badge does not have (U5): the palette rail, the Beat flash switch and the "Dim lights when
  idle" row each follow their own bit.
- A32 Palette presets are stop lists in the app: Sunset, Classic, Ocean, Ember, Forest, Candy, Ice, Gold. "Original" is
  paletteStops = 0. Choosing one is a final write (W3) of paletteStops and its stops.
- A33 The rail is on Studio / Music and Studio / Idle, because the palette colours both. The last swatch is "Yours", the
  person's own palette of 1 to 4 colours, kept on the phone (S1). Before there is one it is a dashed circle with a plus
  that opens the editor. When the badge uses a palette that is not a preset, "Yours" shows that one, selected; choosing
  another palette or preset keeps it on the phone. Edit is offered while "Yours" is selected.
- A34 The editor shows the LED strip with the live preview, the colours, and sliders for hue, saturation and brightness.
  Every change is an ordinary edit (W1..W3), so the badge follows. It starts from the palette in use, or Sunset.
- A35 A palette is one value: an edit that changes any byte of 20..32 marks all of them (amends M2), so two phones can
  not mix their colours.
- A36 Presets (S2) also hold paletteStops, the stops in use, and beatFlash, not the dim fields. A preset saved before
  v3 leaves the palette and the flash alone.
- A37 The preview (L6) follows H2, H4, H9 and H10. The idle cards use the palette too.
- A38 "Dim lights when idle" (Device): never, or after 1, 5, 10, 15, 30 or 60 minutes, and "Dim to" (Off to 100 %) while
  it is on. A value set elsewhere is shown as it is.
- A39 badgectl: `set palette=ff0000,00ff00` (1 to 4 colours) or `palette=off`, `beat-flash=on|off`, `dim-after=MIN|off`,
  `dim-level=0..255`. It refuses them on a badge without the bit.

## VV. Test vectors (C++, Dart and Python must all reproduce these)

- VV1 encode(defaults) = `03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E
  00 00 20` (replaces W1 for encoding). decode(VV1), decode(W1) and decode(V1) all equal defaults().
- VV2 decode(`03 07 00 FF FF FF FF FF FF 00 FF 05 78 79 04 FF 09 00 00 00 05 01 02 03 04 05 06 07 08 09 0A 0B FF 02 F1 FF`) =
  OK, and encoding the result gives
  `03 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08 04 01 02 03 04 05 06 07 08 09 0A 0B FF 01 F0 FF`
- VV3 Lengths 0, 15, 17, 19, 21, 35 and 37 = BAD_LENGTH; VV1 with byte 0 = 02, W1 with byte 0 = 03 and V1 with byte 0 = 03
  = BAD_VERSION.
- VV4 merge(W3's input, base = the result of VV2) = the result of VV2 with byte 1..19 from W3: here the same bytes as VV2's
  result. merge(W1, base = VV2's result) = `03 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 04 01 02 03 04 05 06 07 08
  09 0A 0B FF 01 F0 FF`. merge(V1, the same base) = the same but bytes 16..19 = `08 02 01 08`.
- VV5 The v2 form of VV2's result = `02 00 08 64 C8 3C 28 64 20 05 78 05 78 78 05 14 08 02 01 08`.
- VV6 PLAYER with caps 0xFF, timer off = `01 FF 00 00 00 00 00 00 00`.
- VV7 (C++ and Dart) Lookups with the stops (255, 0, 0), (0, 0, 255), (255, 255, 255):
  line(0) = (255, 0, 0); line(64) = (127, 0, 128); line(128) = (0, 0, 253); line(255) = (85, 85, 85);
  loop(0) = (255, 0, 0); loop(64) = (63, 0, 191); loop(128) = (63, 63, 127); loop(255) = (251, 1, 1).
  With one stop (10, 20, 30) every position gives (10, 20, 30).

## Amendments after review (2026-12-22, Gemini 4 Hydrogen, because GPT-6 could not be reached; these override the above)

The reviewer recomputed VV1..VV7 and found them right.

- VA1 (V6, B31) The library collects the parts of a long write in a buffer of its own, so the 200 ms refresh of the SETTINGS
  value (I17) cannot damage one that is under way (*that part of the finding is rejected*). It can, however, land between
  the end of a write and `onWrite`, which then reads the old value. So loop() sets the value only when it changed, or
  after any write, also one of a wrong length, whose bytes would otherwise stay readable.
- VA2 (V4) "The version it read" includes v1: clients can encode all three. badgectl reads SETTINGS, and PLAYER when a v3
  setting is asked for, before it writes.
- VA3 (A36) A preset saved on a badge without the palette or beat flash bit leaves those fields out, and applying one there
  ignores them. So it neither shows a preview the badge cannot match nor switches off a palette on another badge later.
- VA4 (A32, A35) Choosing a palette writes only the stops it uses; the others keep their bytes. Two palettes are equal when
  their paletteStops and the stops in use are equal.
- VA5 (A33) A badge's palette that is not a preset is shown as "Yours" without replacing the one kept on the phone. It is
  kept when it is edited, or when another palette is chosen and the phone has none yet. Forgetting the phones keeps
  "Yours", like the presets.
- VA6 (Z6) A wake ends the dimming and, by N15, a fading or asleep timer. A running sleep timer goes on.
- VA7 (A37) SPEC-APP M11's "no gaps" does not count the flash pixel.
- VA8 (B32) `loadStored` returns false when neither key is valid. "settings" is written first: it wins on load, so a power
  cut between the two writes keeps the newest common fields.
- VA9 (Z2, H9) The subtractions are guarded: below the limit t is 0, and flashMs never goes below 0.
- VA11 (Z5; coordinator, 2026-12-22) Any valid COMMAND wakes, as Z5 says. A BLE link that becomes encrypted (a paired phone
  or badgectl connected) wakes the lights too: the callback hands its result to loop() as before (I12), and
  `badge::authActions(success, pairingOpen)` says what follows. A failed authentication or an open, unencrypted link
  does nothing. This ends the *dimming* only. A fading or asleep sleep timer stays as it is, because phones reconnect by
  themselves and that must not light up a dark room; N15 is unchanged.
- VA12 (Z7, SPEC-PLAYER N2, N17; 2026-12-22) PLAYER is 10 bytes: `[9] lights`, bit 0 = the idle dimming has reached 0, so
  the idle picture is dark (`Renderer::dimmedOff()`: the dim scale is 0). Other bits are 0 and ignored. It is
  notified when it changes. Older apps ignore the byte (NV3); a value without it (older firmware) means 0. No capability
  bit: absent and 0 mean the same.
- VA13 (A40; amends SPEC-APP P7, P8, PA5) Live says "Resting", "Lights resting" and how to wake them when the badge is
  asleep, or when bit 0 is set and STATUS says an idle picture is showing. The meter is then dark, with or without
  badge frames, and Studio does not say "Live on badge". Dimmed but not off keeps the animation's name. The Device row
  still says "Asleep" for the sleep timer.
- VV8 PLAYER, caps 0xFF, timer off, lights resting = `01 FF 00 00 00 00 00 00 00 01`; without the last byte, or with `FE`
  there, it decodes as not resting. NV1, NV2 and VV6 are encoded with a tenth byte `00`.
- VA10 (V7, found while building) INFO byte 0 (SPEC-OTA T1) carried the same constant; it stays 2 too, so nothing about
  updates changes.
