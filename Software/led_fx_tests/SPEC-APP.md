# Phone app redesign: specification (U = user interface, L = LED preview, W = writes, N = connection, S = storage)

Added 2026-12-22. The look (tokens, type, components, screens) is `Docs/app-design/DESIGN.md`; this file holds the
behaviour that is tested. It replaces the screen descriptions of SPEC-BLE.md A4, SPEC-IDLE.md K1 (the app part) and
SPEC-OTA.md V2, and the "no other runtime dependencies" part of SPEC-BLE.md A1. The byte protocol (P, Q, T), the
update sequence (V3, G2..G15) and its CONFIRM step are unchanged.

## U. Screens

- U1 Three tabs: Live, Studio, Device. Connect is a separate screen shown on first run, after the phones are
  forgotten, and when a remembered badge stays unreachable (N4).
- U2 Every setting of P4/Q1 is reachable: mode and brightness on Live; fall speed, peak hold, comet speed, beat
  sensitivity and classic colour period in Studio / Music; idle animation (8 plus Cycle all), idle speed, minutes
  per animation and idle brightness in Studio / Idle; the six pad thresholds and the hysteresis in Device / Touch
  pads; the volume step in Device. Reset (0x01), forget all phones (0x02) and the firmware update or reinstall are
  in Device. Reset and forget are sent only after a confirmation.
- U3 Everything STATUS reports stays visible: audio link, playing, muted, volume (0..127 shown as 0..100 %) and
  the idle animation showing now.
- U4 "Minutes per animation" is shown only while Cycle all is selected.
- U5 Capabilities: a control that needs newer firmware (volume and mute from the app, now playing and transport,
  palettes, beat flash, sleep timer, dim when idle) exists only when the app holds a working port for it. Today
  there are none, so none of them is shown. A disabled placeholder is never shown.
- U6 The mode rail shows min(STATUS modes, modes the app knows). A selected mode the app has no name for is shown as
  "Mode N" (N counted from 1) and never crashes.
- U7 PADS is subscribed only while the Touch pads page is open and the badge is connected.
- U8 Guided calibration, one pad at a time: (a) hands off, 10 readings, the resting value is their median; (b) the
  person touches the pad; a touch is 3 consecutive readings at or below resting - max(4, resting / 5); the touched
  value is the median of those 3. (c) threshold = floor((resting + touched) / 2), clamped to P4. If the
  resting value is not above threshold + hysteresis the result is rejected as unclear and nothing is written.
  Otherwise the threshold is written as a final write (W3). A wait for a touch longer than 10 s ends as "no touch".
- U9 Errors are plain sentences. The words GATT, bond, characteristic, encrypted and exception text never reach the
  screen, except the OTA messages defined in SPEC-OTA, which are shown as they are.
- U10 Sliders expose label, value, increase and decrease to screen readers. Touch targets are at least 44 x 44.
  Text up to 130 % does not overflow at a 390 pt width.
- U11 With the system's reduce-motion setting on, transitions take no time and the LED glow is off; the LEDs still
  show.

## L. LED preview

- L1 `MeterFrame` is 8 RGB pixels in hardware order: index 0 is the top pixel. A bar grows from index 7 upward.
- L2 `LedFrameSource.frameAt(ms)` returns the frame for a time in ms on the caller's clock. The preview is the
  first implementation; frames sent by the badge can be the second.
- L3 The preview advances in fixed 10 ms steps, so the frames depend only on the settings changes and the times
  they were made at, not on how often it is asked. When asked for a time more than 1000 ms ahead it skips the gap
  and advances at most 100 steps. A time earlier than the last one returns the current frame.
- L4 Every pixel keeps r + g + b <= 255 (R1) in every mode, idle animation and setting.
- L5 The music is simulated: a fixed 120 beats per minute pattern, a pure function of time.
- L6 Music modes follow R12..R16 and idle animations follow D8/E3..E10 with the current settings (fall, peak hold,
  comet speed, beat ratio, colour period, idle speed, cycle minutes, brightness). Bit-exactness is not required.
- L7 The preview shows what is selected in the app (Live and Studio / Music: the selected mode; Studio / Idle: the
  selected animation). "Live on badge" is shown only when connected and the badge is showing that kind of picture
  (music: audio connected and playing and not muted; idle: not playing, not muted).

## W. Writes

- W1 A change updates the screen and the preview in the same frame, before any radio work.
- W2 While a control is dragged, SETTINGS writes start at least 100 ms apart, one at a time; only the newest value
  is kept while waiting (latest wins).
- W3 Releasing, tapping a card and applying a preset are final writes: sent without the 100 ms wait, directly after
  a write that is still running. The last value the person chose is always the last value written.
- W4 400 ms after the last final write, when nothing newer is pending, SETTINGS is read back once and the app shows
  what the badge reports. A read-back that finishes after a newer change is dropped.
- W5 A failed write drops what is pending, tells the person, and reads SETTINGS again if the badge is connected.
- W6 When a STATUS notification reports a mode, or (when not cycling) an idle animation, that differs from the app's
  and no write is pending, running or waiting for its read-back, SETTINGS is read again. So a mode changed with the
  pads is shown, and is not overwritten by the next whole-value write.

## N. Connection

- N1 The app remembers the last badge it read SETTINGS from. At launch it opens Live with the last known settings
  and reconnects without showing Connect.
- N2 When the link drops, the current screen stays, its controls are dimmed and ignore touches, and the link chip
  shows "Reconnecting…". After 20 s it shows "Offline"; the app keeps trying.
- N3 Attempts follow each other after 1, 2, 4, then every 5 s. After a successful attempt the badge's SETTINGS
  replace the app's (nothing typed while offline is replayed).
- N4 After 60 s without success the app shows Connect. If the remembered badge is then seen in the scan, the app
  connects to it by itself, once per appearance of the screen. Tapping the chip while offline opens Connect at once.
- N5 If the badge refuses the remembered phone, the app stops retrying and shows Connect with the pairing refusal.
- N6 Connect picks the strongest badge found (the person can pick another), connects to it and reads STATUS, which
  needs no pairing, to show the pairing window and its seconds left. "Pair this badge" then reads SETTINGS, which
  makes the phone pair. If the link is gone by then, it connects again first.
- N7 During a firmware update the app's own reconnecting is off; the updater owns the link (G8). When the update
  screen closes the app attaches again, or reconnects per N2.
- N8 `BadgeLink` gains two additive members: `connectionChanges()` (true when a link comes up, false when it is
  lost without `disconnect()` being called) and `sendSettings()` (one SETTINGS write, no read-back).

## S. Storage

- S1 On the phone only: the remembered badge (id, name), the last SETTINGS value and the presets. Forgetting the
  phones clears the badge and the SETTINGS value, not the presets.
- S2 A preset is a name plus the lighting fields: P4 bytes 1..7 and Q1 bytes 16..19. It never contains the volume
  step, thresholds or hysteresis, and applying one leaves those unchanged.
- S3 Stored data that cannot be read is ignored (treated as absent), never a crash.
- S4 Dependency: `shared_preferences` (Flutter team), for S1.

## Amendments after review (M1..M11; GPT-6 review, 2026-12-22; these override anything above that disagrees)

- M1 (N7) The update owns the link from before `OtaUpdater.run()` until that call has finished, whatever is on screen.
  Before it starts, pending edits are dropped, the operation in progress is waited for (at most its time limit), and
  the app's STATUS handling and reconnecting stop. The update screen cannot be left while the update runs.
- M2 (W2..W6) Edits are kept per field: an edit marks the SETTINGS bytes it changed. The value sent is the newest value
  known from the badge with only the marked bytes replaced. The app reads SETTINGS before a write when STATUS has
  signalled a change (M7) or when there was no SETTINGS traffic for 2 s. Remaining limit: SETTINGS is written whole,
  so a change made by pads or by another phone between that read and the write (typically under 100 ms) is lost.
- M3 (U8) The median of an even count is the lower middle value; divisions floor. A result is accepted only when
  touched < threshold (after clamping) and resting > threshold + hysteresis.
- M4 (U2) Reset and forget are serialised with SETTINGS operations: pending edits are dropped, the running operation
  finishes, then the command is sent. After reset SETTINGS is read again 400 ms later. During forget the app does not
  reconnect; when the command succeeded the remembered badge is cleared and Connect opens.
- M5 (N2, N3, N8) "Connected" in the app means that STATUS and SETTINGS have been read on this link. Controls work only
  then. Every link has a generation number; results, notifications and timers of an older generation are ignored.
- M6 (W4..W6) Reads never replace a marked (unsent) field. A failed operation drops only the edits it tried to send;
  edits made since stay pending. After a failure SETTINGS is read once; if that fails too the app stops until the
  next edit. The queue uses only `sendSettings()`. Its read-back starts 400 ms after the last send has finished.
- M7 (W6) STATUS[9] is the animation showing, not the selection. SETTINGS is read again when STATUS[1] or STATUS[9]
  differs from the previous STATUS and from the app's value, when the app returns to the foreground, and when
  a tab is opened. A pad change from a fixed animation to Cycle all is only noticed then (or by M2's read).
- M8 (N6) Losing the link on Connect never starts N2's reconnecting. The countdown runs down by itself between STATUS
  notifications. After a loss (the badge drops unpaired links after 30 s) the app connects and reads STATUS again
  after 2 s, unless pairing is in progress.
- M9 (S2) Saving a preset captures the values on screen. Applying one is a single final edit of its fields, so pending
  edits of other fields survive.
- M10 (L3) Asking more or less often gives the same frames as long as no gap between two requests is longer than 1000 ms.
  A longer gap continues from the old state, advanced by 1000 ms.
- M11 (L5, L6) Simulated loudness and bass are the formulas in `led_preview.dart` (`SimulatedMusic`), with fixed seeds, and
  1500 ms are run before the first frame. Tested behaviour: gradient and classic light a run of pixels from the bottom
  with no gaps (except the peak dot); a slower fall speed never shows a lower bar at the same time; classic uses one
  colour per frame; comets appear only after beats and a higher beat ratio never gives more of them; the scanner's
  brightest pixel visits 0 and 7; brightness scales every channel.
- M12 (G9) The confirmation before an update says the same as G9 in the app's words: stop the music, keep the phone next to
  the badge, leave the app open, it takes a few minutes.
- M13 (U6, L6; band modes of SPEC.md, 2026-12-22) Until STATUS has been read the rail shows the first four modes (Y12).
  The preview draws Spectrum, Bass pulse and Mirror by SPEC.md M2..M6 from eight simulated band levels
  (`SimulatedMusic.band`). Tested: bass pulse is one colour per frame, mirror is symmetric about the middle.
