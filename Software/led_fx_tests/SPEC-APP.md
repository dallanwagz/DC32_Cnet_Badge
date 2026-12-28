# Phone app redesign: specification (U = user interface, L = LED preview, W = writes, N = connection, S = storage)

Added 2026-12-22. The look (tokens, type, components, screens) is `Docs/app-design/DESIGN.md`; this file holds the
behaviour that is tested. It replaces the screen descriptions of SPEC-BLE.md A4, SPEC-IDLE.md K1 (the app part) and
SPEC-OTA.md V2, and the "no other runtime dependencies" part of SPEC-BLE.md A1. The byte protocol (P, Q, T), the
update sequence (V3, G2..G15) and its CONFIRM step are unchanged.

Amended 2026-12-22 by `SPEC-V3.md` (A31..A38): palettes, Beat flash and Dim when idle in the app (U5), a palette is one
value (M2), presets hold it (S2), and the flash pixel is not a gap (M11).

Amended 2026-12-22 by `SPEC-PADS.md` (PA31..PA39): the pad editor on Device / Touch pads (U5, U7, BI6), one more reason to read SETTINGS again
(W6), and Live's "Lights off" state.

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
  palettes, beat flash, sleep timer, dim when idle) exists only when the app holds a working port for it. See section P
  for the ones that have one now. A disabled placeholder is never shown.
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
- N6 (two failed pairings in a row: SPEC-PAIR K46) Connect picks the strongest badge found (the person can pick another), connects to it and reads STATUS, which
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

## P. Player features (2026-12-22; replaces the "today there are none" of U5 for these; client of SPEC-PLAYER.md)

- P1 After SETTINGS was read (so the phone is paired) the app reads PLAYER, then subscribes to PLAYER, and to
  NOW_PLAYING if its bit is set. A badge without PLAYER, or a failed read, means no capabilities. Each control is
  shown only when its own bit is set. While the link is lost the last capabilities stay, dimmed like every control
  (N2); connecting to a badge starts again from nothing known about it.
- P2 Subscriptions belong to a link generation (M5) and end with it, before a firmware update, and on "Forget all phones".
  Before an update the command being written is waited for, like a settings write (M1).
- P3 Volume slider: the finger's value shows at once. Writes are at most one per 100 ms, one at a time, latest wins, and
  the released value is always written (as W1..W3). After the release the slider keeps that value until STATUS reports
  it, or 1500 ms after the last write; then it shows STATUS. A failed write shows STATUS and says so once.
- P4 Mute and play/pause are toggles on the badge, so they are sent once per tap, never repeated or merged, and the
  screen changes when STATUS does. Commands are written one at a time in tap order.
- P5 The now-playing card is shown when transport or now playing is supported and an A2DP source is connected. Title, then
  artist (else album). With no metadata it says "Playing" or "Paused". The buttons need the transport bit. The "Sound"
  row (U3) is left out only while the volume slider and the card show the same facts.
- P6 Live meter: LED_FRAME is subscribed only while Live is on screen, the app is in the foreground and the badge is
  connected with the bit set (N21). Frames arrive bottom first and are flipped to L1 order; a frame without exactly 8
  pixels is ignored. Each new frame is blended from the shown one over 100 ms. With no frame for 2500 ms, or with no
  support, the meter shows the preview (L3).
- P7 While badge frames are shown and the badge is showing idle animations, the title is that animation's name, so the
  words match the lights. The mode rail still shows the selected music mode.
- P8 Sleep timer (Device): Off, 15, 30, 45, 60, 90 or 120 minutes; 0x25 or 0x26. The row shows the minutes left, rounded
  up and counted down on the phone from the last PLAYER value, "Fading out" or "Asleep". While fading or asleep,
  choosing Off wakes the lights. Live says "Asleep" instead of its usual line while the badge sleeps.
- P9 PLAYER is read again when the app comes back to the foreground, because timers stop while the phone sleeps it.

Amendments to P (review by Gemini 4 Hydrogen, 2026-12-22, because GPT-6 could not be reached; these override P1..P9):

- PA1 (P2..P4, P8) All player commands (0x20..0x26) share one queue, one write at a time, in order. A new volume replaces a
  waiting one only when that is the newest entry, so a mute after a drag stays after it. Reset, forget and an update
  first drop what waits and let the running command finish. *Rejected:* one queue for SETTINGS and COMMAND together;
  they are different characteristics, their order does not matter, and the BLE library queues operations itself.
- PA2 (P9) The read on return happens only while connected and not updating. If it fails, what was known stays.
- PA3 (P1) Capabilities, track and sleep state are kept while reconnecting to the same badge, until PLAYER has been read
  again; they are cleared when a different badge becomes ready, on the Connect screen and after forgetting.
- PA4 (P3) STATUS can end the hold, and the 1500 ms start, only once the last volume write has finished. A failed write
  during a drag leaves the slider under the finger.
- PA5 (P7, P8, L7) Asleep comes before the idle title, and "Live on badge" (Studio) is not shown while asleep. While
  fading, everything stays as it was.
- PA6 (P7) An animation without a name is shown as "Animation N" (N counted from 1).
- PA7 (P5) The Sound row is left out only when the card has its play/pause button, which shows playing or paused.
  Metadata without any text counts as no metadata.
- PA8 (P6) The preview is shown until the first valid frame; an error on the frame stream counts as no frames.
- PA9 (P4, P8) A failed command drops the ones waiting behind it and is reported once in plain words.

Code review findings (Gemini 4 Hydrogen in place of GPT-6, 2026-12-22):

- PA10 (M4) After a reset the old values are stale at once: an edit made before the read-back reads first. Reset and
  forget do nothing when the link was lost while they waited.
- PA11 (M1) From the start of an update until STATUS and SETTINGS have been read again the app counts as reconnecting, so
  "Try again" and the controls wait for that.
- PA12 (N3) Only one series of reconnect attempts runs; a new one ends the old one's timers.
- PA13 (N6) When a scan ends by itself (Bluetooth switched off), the next one starts after 2 s and reports the problem.
- PA14 (L7) Mute counts only while an A2DP source is connected, as in the firmware.
- PA15 Firmware details belong to one badge and are cleared when another becomes ready.

Pull request review by the coordinator (2026-12-22):

- U12 While the controls are dimmed (N2) screen readers can still read them but not act on them, and hear "Unavailable
  until your badge is connected".
- U13 A drag always ends with its final write (W3): on release, when the system cancels the touch, and when the slider is
  taken off the screen under the finger.
- L8 LED views draw without per-frame garbage where they can: shapes, paints and work buffers are reused, and a new frame
  object is made only when the picture changed. The small previews on the idle cards share one clock at about 15 fps.
- L9 One function maps LED values to screen colours, for the preview and the badge's own frames alike. Hue and saturation
  are kept; brightness is lifted along a gamma curve so that any lit pixel looks like a glowing LED, more power never
  looks dimmer, and an unlit pixel is exactly `surface2`. Below 4/255 of the power cap it fades towards `surface2`.
- N9 The phone's screen is kept awake from the start of a firmware update until it has ended, in every way it can end
  (done, failed, cancelled), and at no other time. If the phone refuses, the update goes on.
- N10 (N4) Once the person has picked a badge or tapped Pair on Connect, the remembered badge no longer connects by
  itself on that screen.
- PA16 (P2, P3) The 100 ms volume gap and a command still being written belong to their link; neither delays the first
  command on the next one.
- PA17 (P5) Android's text for a missing title counts as no title (SPEC-PLAYER NA19), so before anything has played the card
  says "Playing" or "Paused".

## SR. Store readiness (2026-12-22)

Everything short of signing and store submission. No change to firmware or protocol.

**Identity**

- SR1 The display name is "Fony Bitman" on both platforms. Bundle id `com.dallanwagz.fonyBitman`, team `TLYZS5M3LM` and
  applicationId `com.dallanwagz.fony_bitman` do not change.
- SR2 (amended 2026-12-22; it was the LED meter) The icon is the badge on black: a green boombox with its handle, speakers,
  cassette and both LED sticks, lit in `accent` with a peak in `text`. `tool/make_icons.py` writes every file. Below 64 px
  it uses a simpler drawing with fewer and larger parts. iOS icons have no alpha channel. Android has an adaptive icon on
  black, whose picture stays inside the 66 dp safe circle, a monochrome layer that is one single-colour silhouette with
  holes, and square icons for Android 7.
- SR3 From the tap on the icon to the first frame the screen is plain black, in light and dark system themes, on both
  platforms. No logo and no white.

**Bluetooth on the phone**

- SR4 `BadgeLink` gains one additive member: `phoneBluetooth()`, a stream of `PhoneBluetooth` (unknown, ready, off,
  notAllowed, unsupported, locationOff) that starts with the current value. The app decides what to show from this
  only; `unknown` shows no problem.
- SR5 On Connect each problem has its own headline, one plain explanation, and one button when the app can help:

  | State | Button |
  |---|---|
  | off, Android | Turn on Bluetooth (the system asks) |
  | off, iPhone | none; says to use Control Center or Settings (iOS offers no way to do it from an app) |
  | notAllowed, not asked yet (Android) | Continue: opens the system's question |
  | notAllowed, refused once (Android) | Ask again |
  | notAllowed, refused for good, or iPhone | Open Settings: the app's own page |
  | locationOff (Android 11 and older) | Open location settings |
  | unsupported | none |

  While there is a problem the diagram, the list and the pair button are not shown. Where there is no button, a card
  says that the app is waiting for Bluetooth (not for unsupported). "Get help" stays. When the problem is solved
  the screen continues by itself.
- SR6 `off`, `notAllowed` and `unsupported` outside Connect open Connect at once (instead of 60 s of "Reconnecting…",
  N4), also when the link still seems up. During an update they are left to the updater (M1) and looked at when it has
  ended. `locationOff` matters only for scanning, so it is shown on Connect but does not open it.
  When Bluetooth is ready again the remembered badge connects by itself (N4).

**Android permissions**

- SR7 `flutter_reactive_ble` asks for nothing, so the app does. Android 12+: BLUETOOTH_SCAN (`neverForLocation`) and
  BLUETOOTH_CONNECT, one question ("nearby devices"). Android 7 to 11: ACCESS_FINE_LOCATION, and the screen
  says that Android calls Bluetooth scanning "location" and that the app never reads where the phone is. On
  Android 12+ the merged manifest contains no location permission (libraries add one without a limit).
- SR8 The question is only opened by the person's tap, never by itself.
- SR9 Android does not say whether a permission was never asked for or refused for good; both look like "not granted, no
  explanation wanted". Refused for good is assumed only when (a) the system wanted an explanation at some time since
  the last grant (kept on the phone, S1), or (b) a request came back unanswered within 400 ms, so no question was
  shown, or (c) two requests in a row came back so. Dismissing the question once therefore keeps "Continue".
- SR10 The state is looked up again whenever the app returns to the foreground.
- SR11 Bluetooth LE is a required feature, location hardware is not. minSdk 24 and targetSdk 36 (Flutter's own).

**Background**

- SR12 The app needs no Bluetooth in the background: no `UIBackgroundModes`, no foreground service. When it goes to the
  background (lifecycle `paused`; `inactive`, as under a system question or Control Center, does not count) it lets
  the badge go: edits and commands already made are sent, for at most 2 s, then it disconnects. This frees one of the
  badge's three links and ends LED frames and STATUS traffic while music plays.
- SR13 On return it reconnects per N2..N4 with fresh timers. No attempt, scan or timer of N2..N6 runs in the background.
  Returning before the disconnect has happened keeps the link. On Connect the scan starts again and the selected
  badge's STATUS is read again.
- SR14 Exceptions: a firmware update keeps its link (M1); pairing goes on, because the phone's pairing question may be
  answered outside the app. When either ends in the background SR12 applies then.

**Release**

- SR15 `flutter build apk --release` works without a keystore: with `android/key.properties` present it signs with
  that key, without it with the debug key. Play refuses debug-signed uploads, so a forgotten key cannot be shipped, and
  `tool/check_android_release.sh` says which key was used. R8 keeps the BLE library's protobuf messages.
- SR16 iOS 15 minimum. `ITSAppUsesNonExemptEncryption` is false: the app only uses the system's Bluetooth encryption and a
  checksum. The app looks dark whatever the system theme.

**Small screens**

- SR17 At 320 x 568, 375 x 667 and 320 x 640, with text at 100 % and 130 %, every screen, sheet and Connect state has no
  overflow, no word broken in the middle and no text cut off (song titles and names people type may be).

Amendments to SR (2026-12-22; review by Claude Sonnet and by Gemma 4 31B through `harness`, because GPT-6 and Gemini were out
of quota; these override SR1..SR17):

- SRA1 (SR12) iOS may stop the app moments after it went to the background and keeps its Bluetooth link meanwhile. So the
  app takes background time (`beginBackgroundTask`) on entering the background and gives it back after the disconnect.
- SRA2 (SR12) "Sent" means: both queues are flushed without their 100 ms gaps and without a read-back. A confirmed reset or
  forget counts as a command already made and is waited for within the same 2 s. Every pause has a number; returning
  ends it, so its time limit cannot cut a later link.
- SRA3 (SR13) In the background nothing starts: no attempt, scan, probe, countdown or take-back after an update. Going to the
  background starts a new link generation (M5). `BadgeLink.connect()` gives up when `disconnect()` was called
  since it began, and a `disconnect()` that is still finishing never touches a newer link.
- SRA4 (SR13) Returning to Connect restarts the scan, the countdown and the STATUS read only. Refused, the selection, "out of
  reach" and N10 are kept. The seconds left show again once STATUS was read.
- SRA5 (SR14) The app does not end an update's link, but the phone may stop the app in the background. The update then ends in
  success or in a failure that can be retried (SPEC-OTA). When it ends in the background the link is let go. Pairing that
  succeeds in the background remembers the badge and lets it go; pairing that fails there keeps its result on screen.
- SRA6 (SR6) A forget or reset that fails while Bluetooth is off or the app is in the background does not reconnect.
- SRA7 (SR9) A "silent" answer is: not granted, and no explanation wanted afterwards. (b) is a silent answer whose request took
  less than 400 ms, measured until the answer arrived, so a slow question is never mistaken for none. (c) is for
  phones that take longer than that to answer without asking. One request at a time.
  *Rejected:* telling the cases apart with `shouldShowRequestPermissionRationale` alone; it is false in both.
- SRA8 (SR6, N4, N10) The end of a Bluetooth problem counts as a new appearance of Connect: the remembered badge connects by
  itself again, unless it refused this phone or the person picked a badge or tapped Pair.
- SRA9 (SR7) The library's entries are `uses-permission-sdk-23` elements, which a limit on `uses-permission` does not
  touch. They are removed by the manifest merger. `tool/check_android_release.sh` checks the merged result.
- SRA10 (SR4) `unknown` after a known value changes nothing (iOS reports it while Bluetooth restarts).
- SRA11 (PA13) `scan()` no longer reports Bluetooth problems; it waits until Bluetooth is ready.
- SRA12 (SR12, SR13; SPEC-V3 VA11, A35) Returning to the app is a new connection, so it also wakes lights that were dimmed while
  idle. A palette being dragged when the app goes to the background is sent whole, as one value.

## AC. Audio connection (2026-12-22; found in the first hardware pass; overrides U3, P5 and PA7 where they disagree)

The app's own connection carries no music. The phone plays to the badge over a second one (Classic Bluetooth, A2DP), which
only the phone's Bluetooth settings can make. "Audio" below is STATUS a2dpConnected.

- AC1 Live shows a prompt when STATUS has been read and there is no audio, with any firmware: title "Connect for sound" and
  one sentence with the three steps: Bluetooth settings on this phone, choose FONY BITMAN, play something. It is
  part of the page, directly below the badge and the title and above the modes, and blocks nothing. While the link is
  lost it stays, dimmed like every control (N2).
  Without scrolling, all of it is visible at 390 x 844 and at 320 pt wide (320 x 568 and 320 x 640), at 100 % and 130 % text;
  at 390 x 844 and 100 % the mode rail and the brightness slider are fully visible too. To make room the badge is
  smaller while the prompt shows, and below 360 pt width the title is too.
  (Amended 2026-12-22 on the coordinator's decision: the prompt was in the place of now playing, mostly below the fold.)
  With PLAYER bit 8 the prompt can first try, or offer "Connect sound" (SPEC-PAIR K16, K17); these texts are what follows.
- AC2 Without audio the volume slider, the mute button, the now-playing card and the "Sound" row are not shown. The badge ignores
  transport then, and a volume would change nothing that can be heard. The prompt is how U3's "audio link" is shown.
- AC3 When STATUS reports audio the prompt goes and those controls appear by themselves, with the usual transition (none with reduce
  motion) and one success haptic. That also holds when the change is only seen after a reconnect, which is the normal
  case: going to the phone's settings puts the app in the background (SR12). A badge that has audio from the start
  gives no haptic.
- AC4 Android has a button that opens the system's Bluetooth settings, or the phone's main settings if there is no such page. An
  iPhone offers no public way to open that page, so there is no button; the text names the path
  "Settings > Bluetooth". The difference is decided by `PhonePort.isAndroid`.
- AC5 First run, step 2 of 2: when a badge that was not the remembered one has just been paired on Connect and there is no
  audio, the same steps, numbered, fill the screen before Live opens, with "Skip for now". Holding Play and the phone's pairing
  question together are step 1. The step ends by itself when STATUS reports audio (success haptic).
  With PLAYER bit 8 the step first tries by itself, at most 12 s (SPEC-PAIR K16, K19), then shows the numbered steps.
- AC6 The phone remembers (S1) that audio was seen on a paired badge, at any time, or that the step was skipped. After that the
  step is never shown again, also not after "Forget all phones" or with another badge, and Connect no longer counts
  steps. Audio of a badge that is not paired yet does not count.
- AC7 The step stays while the link is lost and says that it is reconnecting. N4 and SR6 still open Connect; when the badge is
  back the step continues. If the app is closed during the step, the next launch opens Live, where the prompt is (N1).
- AC8 The app does not say that the phone may list the badge twice. That could not be verified on an iPhone.

## BI. The badge illustration (2026-12-22; replaces the two-stick meter everywhere)

- BI1 The app shows the badge as it is: the green board with its handle, two black speaker boxes with two drivers each, the pad row,
  "FONY BITMAN" in silver between the knobs PWN and L33T, and the yellow cassette with a white label. It is drawn in code from
  board positions in millimetres (KiCad), so it is sharp at every size, and never distorted. No picture file is used.
- BI2 Both sticks show the same eight pixels, pixel 0 at the top, with the colours of L9 and a glow. Frames come from the same
  sources as before (L2, P6). Without a source the pixels are unlit.
- BI3 The reels turn, and the three lamp groups around them step every 150 ms as in the firmware, while the badge is connected,
  has audio and plays. Muted music still turns them. When it stops they stay where they are.
- BI4 The pads are in the real order: Play, Rwd, Fwd, Vol-, Vol+, Mute. A pad under a finger is lit in `text`; the pad to use next is
  `accent` with a ring that runs outward.
- BI5 Connect highlights Play until the pairing window is open. While it is open the sticks pulse blue exactly as the badge does
  (one second, blue 10..120..10), and Play is no longer highlighted.
- BI6 Touch pads lights every pad the badge reports as touched. Calibration also highlights the pad being measured, until
  its result is known. Without readings no pad is lit. The bars below remain, and say it to screen readers.
- BI7 Live: the badge is on top at full width, the eyebrow and the title below it. A line under the title is shown only when it
  explains a state (resting, idle animation), not for music modes; screen readers hear the mode's description with the badge.
  At 390 x 844 and 100 % text the mode rail and the brightness slider are fully visible without scrolling, in every state.
- BI8 With reduce motion the reels, the ring, the pairing pulse and the glow stand still or are off (U11). The badge is one image
  with one label for screen readers. What never changes is painted apart from what moves (L8).
- BI9 The firmware update screen shows its progress on the sticks of the same badge. The palette and idle views in Studio keep the
  horizontal strip, which is easier to compare while editing.
