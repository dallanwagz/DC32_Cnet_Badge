# Touch pad map: specification (PM = map and firmware, PS = settings v4, PA = app and tools, PV = vectors)

2026-12-22. What each touch pad does can be chosen. Every earlier spec stays true unless a rule here overrides it. STATUS,
PADS, INFO, the OTA characteristics, the commands and the mode numbers do not change. The scan (10 ms), the debounce
(30 ms), the thresholds and the hysteresis do not change either; this starts where a pad counts as pressed or released.

## PM. Actions and the map

- PM1 The map holds two actions for each pad, in board order (Play, Rwd, Fwd, VDn, VUp, Mute): **tap** and **hold**. An action is
  one byte. Numbers are never reused; later ones are appended.

  | code | action | exactly |
  |---|---|---|
  | `00` | nothing | |
  | `01` | play or pause | as the Play tap did: ignored without an audio source, never starts music during an update (G6) |
  | `02` / `03` | next / previous track | ignored without an audio source |
  | `04` / `05` | volume up / down | one volStep, with the volume overlay; leaves mute as before; **repeats** |
  | `06` | mute on or off | with its overlay |
  | `07` / `08` | next / previous music mode | saved; with the mode overlay, also while no music plays |
  | `09` / `0A` | next / previous idle animation | 0..7 and 8 = cycle all, round and round; saved |
  | `0B` / `0C` | next / previous look | `07` / `08` while an audio source is connected and playing, else `09` / `0A` (J1) |
  | `0D` / `0E` | brighter / darker | brightness + or - 25, kept within 8..255; saved; **repeats** |
  | `0F` | lights off or on | PM9 |
  | `10` | sleep timer | PM10 |
  | `FF` | open the pairing window | only as Play's hold, and always there (PM5) |

  There is no "next palette": the presets are lists in the app, the badge does not know them, and stepping would overwrite a
  palette of the person's own that no phone has kept.
- PM2 Defaults, which are what the pads did before: Play `01 FF`, Rwd `03 0C`, Fwd `02 0B`, VDn `05 00`, VUp `04 00`, Mute `06 00`.
- PM3 `04`, `05`, `0D` and `0E` are the **repeating** actions. As a tap they run at the press, again 600 ms later and then every
  250 ms while the finger stays. As a hold they run once, like every hold action.
- PM4 **A pad never both repeats and holds.** When the tap repeats, the hold is `00`; a map that says otherwise is corrected (PM6).
- PM5 **Play's hold is fixed.** Holding Play for 3000 ms opens the 60 s pairing window, whatever the map says: it is the only way to
  let in a new phone. The dispatcher does not even look at the map's byte, so a damaged map cannot take it away. For PM4 Play's tap
  cannot be a repeating action.
- PM6 Correction. The badge never rejects a value of the right length and version because of its map; it corrects it against the
  map it has (`base`), pad by pad, in this order:
  1. a tap or hold that is not in PM1's table, or is `FF`, becomes base's;
  2. Play's hold becomes `FF`; a repeating tap on Play becomes base's tap;
  3. when the tap repeats, the hold becomes `00`.
  So base's own rule-abiding map is never made worse, and the client reads back what was accepted (W4).
- PM7 When things run. With t the debounced press:
  - hold is `00`: the tap action runs at t (and repeats, PM3). The release does nothing.
  - hold is anything else: it runs once at t + 800 ms (Play: 3000 ms) if the pad is still pressed and touching; the tap action
    runs at the debounced release if the hold did not run.
  A repeat or a hold is looked at only in a scan that neither pressed nor released the pad and in which the finger is on it. With
  PM2 this is, scan for scan, what the firmware did before; a test replays random touches against the old code.
- PM8 **A press keeps the map it began with.** Both actions are taken at the debounced press. A map that changes under a finger (an
  app, a reset) counts from the next press, so a press can neither run half of the old and half of the new, nor run twice.
- PM9 Lights off or on. A switch of its own, not a setting: not saved, on after a restart. Off means the finished frame is black,
  music playing or not (not the OTA picture, U3); everything goes on underneath. It ends by this action, an accepted SETTINGS write, a reset, and
  the pairing window opening, because its blue pulse must be seen. Other pads, other commands, music and a phone connecting leave it off:
  somebody chose it. If the lights were dark at the press (switched off, asleep or fading out by the timer, or dimmed to off), the
  action turns them on, whatever the press itself already woke (N15, Z5).
- PM10 Sleep timer. If a timer was active at the press (running, fading or asleep) the action cancels it, else it starts one of
  30 minutes. New overlays say which, because an unnoticed timer would stop the music later: EVENT_SLEEP_ON shows amber (120, 60, 0) on
  the lowest n pixels, n = 8 - 8 * e / 1200 (e = ms since the event), falling; EVENT_SLEEP_OFF shows n = 1 + 8 * e / 1200, rising.
  Both are ordinary overlays (D5, C2). A timer started from the app shows none, as before.
- PM11 Every debounced press wakes the lights (N15, Z5), also on a pad with nothing assigned.
- PM12 Accidental touches. Nothing on the list loses anything: no reset, no forgetting, no pairing except Play's 3 s. Every action is
  undone by the same pad or its neighbour. Pads are judged each by itself, so a finger that also rests on a neighbour can neither delay
  nor cancel Play's hold. *Rejected:* ignoring a hold while another pad is down. It would change today's behaviour (PM2),
  and one pad reading low by itself (a wet board, a bad threshold) would then switch off every hold.
- PM13 Actions run in loop() at the moment of the scan, as before. The dispatcher (`badge_pads.h`) is pure: press, still held,
  release in; at most one action out. Commands from the app use the same functions as the actions.

## PF. Rewind and Mute held together: forget all phones (2026-12-26; amends PM12, PM13 and PMA6)

The way out when no phone has a working link: it needs neither app, computer nor USB. The owner said yes to it after PR 23.

- PF1 **Rwd and Mute held together for 10 s** start "Forget all phones", the same as command 0x02 (SPEC-PAIR K6, K24). Only this gesture deletes anything; PM12 and PMA6 stay true for every action of the map.
- PF2 Why these two. They are 64 mm apart with three pads between them, so no finger, thumb or slip reaches both. **Play has no part in it**, although it is even further from Mute: holding Play for 3 s is how
  people pair, and if Mute read low by itself (PM12), holding Play too long would forget every phone. Fwd and Rwd together, or VUp and Mute, are neighbours. No gesture uses two pads otherwise.
- PF3 Why 10 s: more than three times the longest other hold (Play, 3 s), twelve times that of the other pads, and long enough to see the lights and let go.
- PF4 It begins at the debounced press of the second pad, if the first was pressed at most 1000 ms before, no other pad is pressed, and neither pad is left over from an earlier try (PF6). So a pad that reads low for good
  cannot be one of the two by accident. It ends without effect when either pad is released or any other pad is pressed: a hand laid on the board, water or a bag press more than two.
  *Cost:* while a third pad is stuck low the gesture does not work. USB remains.
- PF5 **It is not in the map** and has no action number. It looks at pads, not at what they do, so no map, app, preset or reset can move or block it. The thresholds are settings as before.
- PF6 While it runs, and after it until each of the two is released, these two pads do nothing else: no action at the second press, no repeat, hold or tap. The first pad's press came before and has run as always (PM7); if it was
  mute on or off, that is undone, so nobody pairs again with a muted badge. A look changed by Rwd's 0.8 s hold before the second press stays. The other pads, Play's hold included, never notice anything (PM5).
- PF7 Refused while a firmware update runs or the badge is about to restart after one (as G6), at the start and again at the end of the 10 s. The end looks and starts under the OTA Gate (SPEC-PAIR K32); so does command 0x02 now.
  While a forget runs, the gesture does not begin. Should command 0x02 start one during the 10 s, there is still only one forget. At the end of the hold:
  - it still runs: RUNNING, then its end;
  - it ended meanwhile and no bond is left: DONE at once, nothing is started; if it could not remove a bond: REFUSED at once, nothing is started (K24 tries again);
  - it removed every bond, but a phone has paired since: that phone was not part of it, so the hold starts a forget as usual.

  (Amended after the review of PR 24: a forget that ended during the hold was not remembered, and the hold started a second one.)
- PF8 Lights, drawn by the renderer, above everything in D5, above the update's picture, and also when the lights are switched off (PM9), asleep or fading. Brightness counts (C2). All sums are at most 255 (R1).
  | picture | when | pixels |
  |---|---|---|
  | HOLDING | the 10 s | red (160, 0, 0) on the lowest n, n = 8 - 8 * e / 10000, never below 1: a bar that runs out |
  | RUNNING | the 10 s are over, the badge forgets (up to some 20 s) | all white (40, 40, 40) |
  | DONE | no bond is left | all white (85, 85, 85), 200 ms on, 200 ms off, for 1200 ms |
  | CANCELLED | let go too early, or a third pad | all amber (120, 60, 0) for 1200 ms, steady |
  | REFUSED | PF7, or some bond could not be removed (the next start tries again, K24) | all red (160, 0, 0), blinking like DONE |

  e = ms since the picture was asked for. A new picture replaces the old one. RUNNING and DONE are only shown after this gesture, not for 0x02 alone or a forget that goes on after a restart.
- PF9 Everything happens in loop(): the scan, the gesture (`badge_pads.h`, pure), the lights and the start. No callback is involved. Protocol, settings and capabilities do not change.
- PF10 After it the pairing window is not opened: Play stays the only way to let a phone in (I11). The phone still has its own half of the pairing and must forget the badge too.

## PS. Settings v4

- PS1 PROTO_VERSION = 4. SETTINGS is 48 bytes: bytes 1..35 as in v3, byte 0 = 4, then for pad i (0..5): byte 36 + 2 * i = tap, byte
  37 + 2 * i = hold.
- PS2 Valid values are 48 bytes with byte 0 = 4, and the three of V2. V3's merge rule holds: a v1, v2 or v3 value leaves the map
  as it is, so an older app cannot wipe it. V4..V6 hold for v4 as they did for v3.
- PS3 Storage (extends B32): "settings" stays the v2 value and "settings3" stays the 36-byte v3 value, so firmware that the badge may
  roll back to still finds everything it knows; the new key "settings4" holds the 48 bytes. Loading: defaults, then "settings4",
  "settings3", "settings", each if valid. Saving: "settings", "settings3", "settings4", in this order (VA8).
- PS4 Capability bit 10 (N3, K9): the pad map. This firmware reports `0x7FF`, or `0x4FF` with K4's feature off.
- PS5 PLAYER is 11 bytes. Byte 9 bit 1 = the lights are switched off (PM9). Byte 10 counts, modulo 256, the settings a pad has
  changed since the start. Both notify when they change. STATUS does not show a brightness, so without the count an app
  would go on showing the old one. Older apps ignore both; absent means 0.
- PS6 Command 0x01 restores the default map like every setting.

## PA. App and badgectl

- PA31 (U5) The editor exists only when bit 10 is set. Without it Touch pads is as before.
- PA32 Clients keep a map byte they do not know as it is, show it as "Another action", and write it back. So an app does not wipe an action that
  newer firmware has. Only the badge corrects (PM6). The app never offers what PM6 would change: Play's tap has no repeating
  actions, choosing a repeating tap also sets the hold to `00`, and the hold of such a pad cannot be chosen.
- PA33 A pad's two bytes are one value: changing one marks both (as A35).
- PA34 Device / Touch pads shows the pads close up, drawn by the same illustration; each pad is a target of at least 44 x 44 at 320 pt
  width. Tapping one selects it: it is `accent` with a still ring. Pads the badge reports as touched light up as before (BI6), also the
  selected one. Below it the pad's Tap and Hold rows open a sheet with the actions, the present one checked; choosing is a final write (W3).
- PA35 Play's hold row is locked and says that it always opens pairing, and why. For a repeating tap the hold row says that holding repeats it.
- PA36 "Restore default pads" is shown while the map differs from PM2, asks first, and writes only the map.
- PA37 Presets do not hold the map (S2). Calibration is unchanged.
- PA38 When PLAYER's byte 10 changes, SETTINGS is read again (as W6). The first value on a link is only remembered.
- PA39 (VA13) While byte 9 bit 1 is set, music or not, Live says "Lights off" and how to get them back, the badge is drawn dark, and Studio does not say
  "Live on badge". Asleep comes before it.
- PA40 badgectl: `pads` stays the live readings; `pads map` shows the map; `pads set PAD.tap ACTION [PAD.hold ACTION ...]`; `pads
  defaults`. It refuses Play's hold, a repeating tap for Play and a hold on a pad whose tap repeats, with the reason. A new repeating tap
  clears the hold and says so. It needs bit 10.

## PV. Test vectors (C++, Dart and Python must all reproduce these)

- PV1 encode(defaults) = `04 00 FF 19 3C 14 0F 0F 0A 14 14 14 14 14 14 03 08 0A 02 FF 00 3A 1F FF C8 1F E0 FF 2E 88 FF 9A 2E 00 00 20
  01 FF 03 0C 02 0B 05 00 04 00 06 00` (replaces VV1 for encoding). decode(PV1), decode(VV1), decode(W1) and decode(V1) all equal
  defaults(). The v3 form of the defaults is VV1.
- PV2 Lengths 35, 37, 47 and 49 = BAD_LENGTH; PV1 with byte 0 = 03 and VV1 with byte 0 = 04 = BAD_VERSION.
- PV3 Correction, map bytes only. The input `04 00 63 10 0D 07 05 01 00 00 FF 63` on the defaults gives
  `01 FF 03 10 0D 00 05 00 00 00 06 00`; on the base `02 FF 0F 09 10 0F 01 06 07 08 0B 0E` it gives `02 FF 0F 10 0D 00 05 00 00 00 0B 0E`.
- PV4 merge(VV1, base = the defaults with PV3's second base as map) keeps that map. So do W1 and V1.
- PV5 The defaults with the first result of PV3 as map encode to PV1's first 36 bytes and that map.
- PV6 PLAYER, caps 0x7FF, timer off, lights switched off, 5 changes = `01 FF 07 00 00 00 00 00 00 02 05`. Without the last two bytes:
  not switched off, 0 changes. NV1, NV2, VV6, VV8 and KV7 are encoded with an eleventh byte `00`, and this firmware's own value (KV7) has
  caps `FF 07`.

- PV7 (PF) Rwd at 0, Mute at 1000 ms: begins; at 1001: does not. Begun at t: nothing at t + 9999, done at t + 10000, once. Either pad released, or any other pad pressed, before that: cancelled, once, and holding on does nothing; both
  released and pressed again: begins. A third pad down before: does not begin. The same with every map, in either order, and across the wrap of the clock. Any other two pads: never.
- PV9 (PF7) Hold begun, 0x02 starts a forget. It ends during the hold: at the end DONE, or REFUSED when it failed, and nothing starts; with a new bond: starts. It ends after the hold: RUNNING, then its end, once. No 0x02: starts, RUNNING,
  then its end. A forget that ended before the hold began, or during a hold that was cancelled, does not count. A forget nobody holds for shows nothing.
- PV8 (PF8) HOLDING at e = 0, 1249, 1250, 8749, 8750, 9999, 20000: 8, 8, 7, 2, 1, 1, 1 pixels. The timed pictures: gone at 1200. With pairing open, a phone bonded and the link flash: still these pictures.

## Amendments after review (2026-12-22, GPT-6; these override the above)

The reviewer recomputed PV1..PV6 and found them right.

- PMA1 (PS5, PA38) The count in PLAYER goes up only once the readable SETTINGS value holds the change (the 200 ms refresh, I17). Else an
  app could react by reading the old value and write it back.
- PMA2 (PA33) "One value" also holds for what was sent: the app forgets an edit of a pad's pair, or of the palette, only when none of its
  bytes was edited again since. Else a new tap could go out with the hold of somebody else.
- PMA3 (PA38) The app reads SETTINGS before PLAYER when it connects, so a change in between would go unseen. With bit 10 the first value on a
  link therefore leads to one more read.
- PMA4 (PM3) There is one repeat for each scan at most, and the next one is due 250 ms after the scan that ran it. Late repeats are not
  caught up. This is what the firmware did before.
- PMA5 (PM9) Only the switch gives way to the pairing window. A sleep timer that runs out while the window is open darkens its pulse, as
  before; the window stays open. *Rejected:* an exception to the timer, which would change today's behaviour.
- PMA6 (PM12) "Undone by the same pad or its neighbour" holds for the default map only; a map of one's own may have a "next" without a
  "previous". What holds for every map: no action deletes or forgets anything, and the app can set back whatever a pad changed.
- PMA7 (PM1, PS5; found by GPT-6 in the code) A brightness step at the limit changes nothing: it is not saved and not counted. Else holding on
  would keep putting off the save of the steps before it.
