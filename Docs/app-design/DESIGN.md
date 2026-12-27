# Fony Bitman app: design system

The source of truth is the Paper file "Fony Bitman app"
(https://app.paper.design/file/01MAFPER511VWD58150TAC8GAV). The four screenshots in this folder are a
snapshot of it. If the Paper MCP tools are available, read exact values from the file
(`get_computed_styles`, `get_jsx`); otherwise use the values below.

| Screen | Image | Replaces |
|---|---|---|
| Connect | `01-connect.jpg` | `scan_screen.dart` |
| Live (home) | `02-live.jpg` | Lights tab, top half |
| Studio | `03-studio.jpg` | Lights tab sliders, idle animations |
| Device | `04-device.jpg` | Pads tab, Settings tab, firmware section |

## Direction

A hi-fi cassette deck front panel. The badge is a Walkman parody, so the app is a black instrument panel
with one orange accent. The only other colours on screen are the badge's own: its picture and its LEDs. The badge
itself, with its LEDs live, is the hero.

The bar to clear: this is the app for a $150 RGB Bluetooth speaker. Controls respond on the same frame as
the finger, nothing blocks on the radio, and every state (searching, pairing, reconnecting, updating,
failed) has a designed screen with plain words.

## Tokens

| Token | Value | Use |
|---|---|---|
| `bg` | `#000000` | Screen ground |
| `surface` | `#161616` | Panels, slider tracks, cards |
| `surface2` | `#242424` | Raised controls, unlit pixels, inactive slider fill |
| `line` | `#2E2E2E` | 1 px dividers |
| `text` | `#F4F1EA` | Primary text, primary button fill, brightness fill |
| `muted` | `#9A9A9A` | Secondary text, inactive icons |
| `accent` | `#FF5A1F` | The single accent: selected mode, active tab, switches, eyebrow labels, update card |
| `ok` | `#3DDC84` | Connected dot only |
| `danger` | `#FF6B6B` | Destructive row text only |

Text on `accent` and on `text` fills is `#000000`.

Radius: 10 (pixels), 18–20 (cards, sliders), 24–28 (hero cards), 999 (buttons, chips).
Spacing: 4, 8, 12, 16, 24, 32. Screen side padding is 24.

## Type

Bundle the fonts as assets (all three are OFL). Do not fetch fonts at run time.

| Role | Font | Size / line | Weight | Tracking |
|---|---|---|---|---|
| Display | Archivo | 44–46 / 44–48 | 800 | −0.03 em |
| Card title | Archivo | 26 / 28 | 800 | −0.02 em |
| Item title | Archivo | 17–18 | 700 | 0 |
| Body | Inter | 16 / 23 | 400–500 | 0 |
| Secondary | Inter | 14 / 20 | 400 | 0 |
| Button | Inter | 16–17 | 600 | 0 |
| Eyebrow label | JetBrains Mono, upper case | 12 | 500 | +0.16 em |
| Readout (numbers) | JetBrains Mono | 15 | 500 | 0 |

Nothing smaller than 12. Section labels are mono eyebrows (`MODE`, `PALETTE`, `FEEL`), not headings.

## Components

- **Badge illustration.** The real badge, drawn in code (`lib/ui/badge_illustration.dart`) from board positions in
  millimetres; 230 : 140, full width on Live. Board `#23683B`, pad band `#1D5731`, speakers `#111214`, silver print
  `#C9CCD1`, cassette `#D7B539`. Both sticks show the same 8 pixels: pixel 0 at the top, a bar grows upward, lit ones glow,
  unlit ones are `surface2`. They animate at 60 fps from a Dart preview of the selected mode, and from the badge's own
  frames when the firmware provides them. The reels turn while music plays. Pads: touched is `text`, the one to use
  next is `accent` with a ring that runs outward, the one being edited is `accent` with a still ring. The pad editor shows
  the pads close up from the same drawing, each one sixth of the width. A compact version without fine lines is used where it is small. Mock-ups:
  `05-live-badge-hero.jpg`, `05-badge-illustration.jpg`; rules: SPEC-APP BI1..BI9.
- **LED strip.** The same 8 pixels laid out horizontally, used in Studio and the palette editor as the preview.
- **Mode card.** 112 × 92, radius 18, a 4-dot mini preview and the name. Selected: `accent` fill, black
  text. They sit in a horizontally scrolling rail that bleeds off the right edge.
- **Fill slider.** Control-centre style: 64 high, radius 20, the fill is the value. Label left, mono
  readout right. Drag anywhere on it. Used for brightness and volume on Live.
- **Line slider.** 6 px track, 22 px thumb, label and human-readable value above (`Snappy`, `0.6 s`), not
  raw numbers. Used for tuning in Studio.
- **Palette swatch.** 64 px circle with the palette gradient, name below. Selected: 2 px `text` ring with
  a 3 px black gap. "Yours" is a dashed circle with a plus until the person has made one.
- **Color slider.** A line slider whose 24 px track shows the colors it chooses from; the 28 px thumb is filled
  with the chosen one. Hue, saturation and brightness in the palette editor.
- **Row.** 16 px label, optional 14 px `muted` description, value and chevron right, 1 px `line` divider.
  No boxed cards around lists.
- **Primary button.** 60 high, radius 999, `text` fill, black label. One per screen.
- **Update card.** `accent` fill, black text, black button. The only large area of accent in the app,
  shown only when an update is available.
- **Sound prompt.** Compact `surface` card, radius 20, between the hero and the mode rail while no phone is connected for
  music: item title, one `muted` sentence, and on Android a 44 high primary button. The badge shrinks to 256 wide (230 below
  360 pt width, less with large text) to make room, so nothing of it is below the fold. The first run has a full screen with the same steps, numbered (mono
  numbers in `muted`), as step 2 (SPEC-APP AC1..AC8).
- **Tab bar.** Live, Studio, Device. Active is `accent`; 1 px `line` on top.
- **Link chip.** Top right of Live: dot plus `Connected`, `Reconnecting…` or `Offline`.

## App icon

The badge as a boombox on black, lit LEDs in `accent` with a `text` peak (chosen 2026-12-22 over the LED meter). Its green
is lighter than the board in the app (`#2B7F48`) so it holds up when small. Below 64 px a simpler drawing is used: four
plain speakers, LED bars instead of pixels, no pads. The Android themed icon is a one-colour silhouette. `06-icon.png`
shows the result at real sizes and under Android's masks; `06-icon-proposal.png` is the comparison it was chosen from.
Drawn by `Software/badge_app/tool/make_icons.py`; rule: SPEC-APP SR2.

## Behaviour

- **Optimistic controls.** A drag updates the UI and the preview at once. Writes to the badge are
  coalesced (latest value wins, at most about 10 per second while dragging, always a final write on
  release). The firmware saves 2 s after the last change, so dragging does not wear flash.
- **Haptics.** Selection click on mode and palette change, light impact at slider ends and on switches,
  success and error notifications for pairing and updates.
- **Motion.** 150–250 ms, ease-out, for selection and screen changes. The mode card selection and the hero
  title change together. Respect the OS reduce-motion setting (the LEDs still show, without glow; reels and pulses stand still).
- **Connection.** Remember the last badge and reconnect on launch without showing Connect. While
  reconnecting, keep the last screen, dim the controls and show `Reconnecting…` in the link chip. Connect
  is shown for first run, after Forget, or when reconnection fails for a while.
- **Pairing that fails twice.** The intro of Connect (eyebrow, display title, one sentence) changes to `Turn Bluetooth off and on.`; no extra card or
  dialog. The primary button is `Try again`. A closed pairing window keeps its own words (SPEC-PAIR K46).
- **Words.** Plain and short. Say what happens to the badge (`If anything goes wrong, your badge keeps the
  old version`). No protocol words (`GATT`, `bond`, `characteristic`) in the UI.
- **Accessibility.** Every control has a semantic label and value; sliders are adjustable with VoiceOver
  and TalkBack; touch targets are at least 44 pt; text scales to at least 130% without clipping.

## Feature map

Items marked (fw) need firmware that is being added in parallel; the UI must hide or disable them when
the connected badge does not report support, never show a dead control.

- **Live:** the badge with its live LEDs, current mode name, mode rail, brightness, volume
  and mute (fw: set from the app), now-playing title and artist with play/pause/skip (fw).
- **Studio / Music:** palette choice and custom colours (fw), fall speed, peak hold, comet speed, beat
  sensitivity, beat flash (fw). Presets saved in the app.
- **Studio / Idle:** the same palette choice (fw), idle animation grid with previews, speed, cycle time, idle brightness.
- **Device:** firmware update card and progress, touch pads (what each does (fw), live readings, guided calibration), sleep
  timer (fw), dim when idle (fw), paired phones, volume pad step, reset, about.
