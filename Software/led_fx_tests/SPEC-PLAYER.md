# Player link: specification (N = rules, NV = test vectors)

2026-12-22. What a speaker app needs on top of `SPEC-BLE.md`: transport and volume from the phone, now-playing text,
a live mirror of the LEDs, a sleep timer, and a way to tell which of these a badge has. STATUS, SETTINGS, PADS, INFO
and the OTA characteristics do not change. Integers are little-endian. Audio comes first: every rate below is a
ceiling, not a target.

Amended 2026-12-22 by `SPEC-V3.md`: capability bits 5 palette, 6 beat flash, 7 dim when idle, and a tenth
PLAYER byte that says the idle lights are off (VA12).
Amended 2026-12-22 by `SPEC-PADS.md`: capability bit 10 pad map, bit 1 of the tenth PLAYER byte and an eleventh byte (PS4, PS5).

## Protocol

- N1 New characteristics in the badge service (UUIDs differ from the service only in the first group):

  | UUID | Name | Props | Security | Size |
  |---|---|---|---|---|
  | `3be38368` | PLAYER | read, notify | open, like STATUS | 9 B |
  | `3be38369` | NOW_PLAYING | read, notify | encrypted (value and CCCD) | 8..180 B |
  | `3be3836a` | LED_FRAME | notify only | encrypted CCCD | 25 B |

- N2 PLAYER: `[0] layout version = 1, [1..4] capability bits (uint32), [5] sleep state, [6..7] sleep seconds left
  (uint16), [8] sleep minutes that were set`. Later layouts only append bytes: a decoder rejects a value shorter than
  9 bytes or with version 0, and ignores extra bytes. PLAYER is open so an app can ask what the badge supports before
  it pairs; it holds nothing private.
- N3 Capability bits: 0 transport (0x20..0x22), 1 volume (0x23, 0x24), 2 now playing, 3 LED frames, 4 sleep timer
  (0x25, 0x26). This firmware reports `0x0000001F`. Unknown bits are ignored. **No PLAYER characteristic means no
  capabilities.** A later feature takes the next bit. A client uses a feature only when its bit is set, and never
  infers one from the firmware build.
  Bits 8 and 9: SPEC-PAIR K9.
- N4 COMMAND (amends P6 of SPEC-BLE.md): the first byte is the command, and the length must be exact.
  0x27 (the badge calls the phone, for sound): SPEC-PAIR K10.

  | bytes | command |
  |---|---|
  | `01` | reset settings (as before) |
  | `02` | forget all phones (as before) |
  | `20` | play/pause toggle |
  | `21` | next track |
  | `22` | previous track |
  | `23` | mute toggle |
  | `24 vv` | set volume; vv above 127 counts as 127 |
  | `25 mm` | start the sleep timer, mm minutes; 0 is ignored, above 240 counts as 240. Restarts a running timer |
  | `26` | cancel the sleep timer |

  Any other first byte or length is ignored. There is no reply; the effect shows in STATUS or PLAYER.
- N5 NOW_PLAYING: `[0] layout version = 1, [1..4] duration in ms (uint32, 0 = unknown), [5] title bytes, [6] artist
  bytes, [7] album bytes`, then the three texts back to back, UTF-8, no terminators. Limits: title 72, artist 52, album
  48 bytes, so the longest value is 180 bytes and fits one notification at the smallest MTU iPhones use (185).
  **Empty state:** 8 bytes, every length and the duration 0. It means "nothing known", which is also what a source that
  never sends metadata gives; the app then shows only STATUS. A notification carries at most MTU-3 bytes. A decoder
  that gets fewer bytes than the lengths announce rejects the value, and the client reads the characteristic instead.
  Extra bytes are ignored.
- N6 Text: copy whole, valid UTF-8 code points while they fit the limit, so a cut never splits a code point. An invalid
  byte (bad lead or continuation byte, overlong form, surrogate, above U+10FFFF, or a sequence cut off by the end of
  the text) becomes one `?` and copying continues with the next byte. Control characters (below 0x20, and 0x7F) become
  a space. Text ends at the first NUL.
- N7 LED_FRAME: `[0] number of pixels = 8`, then r, g, b for each pixel, pixel 0 first. Pixel 0 is the bottom of the
  meter (where a bar starts). The values are exactly what was sent to the LEDs after brightness, the OTA picture and the
  sleep fade, so r+g+b <= 255 always holds and an app may want to brighten them for a screen. A decoder requires
  length = 1 + 3 * pixels, pixels >= 1.

## Badge behaviour

- N8 Command queue. The BLE callback parses and appends to an 8-entry queue under a mutex; only `loop()` runs commands,
  in order, through the pad handlers' code (I13 and the existing volume and mute functions). A set-volume that arrives
  while the newest waiting entry is also a set-volume replaces it, so a slider drag keeps one entry and its last value.
  When the queue is full a new command is dropped.
- N9 Rate. At least 300 ms between two transport commands, and at least 100 ms between two volume-class commands (mute,
  set volume). A command that must wait holds the ones behind it, so order is kept. One command per `loop()` pass.
- N10 Set volume leaves the muted state and shows the volume overlay, like the volume pads. Transport follows the pads:
  ignored with no audio source, and play does not start music during an update (G6).
- N11 Metadata. The sink asks for title, artist, album and playing time only. The callback (Bluetooth task) copies
  one attribute into a guarded staging record. Attributes come one at a time with no end marker, so a batch ends when
  200 ms pass with no attribute; `loop()` then publishes it. The first attribute after a finished batch, or an attribute
  already seen in the current batch, starts a new batch with every field empty, so a field the source does not send is
  empty and never left over from the last track. Playing time is decimal digits; anything else, or a value that does
  not fit 32 bits, is 0.
- N12 The A2DP source disconnecting clears NOW_PLAYING at once. NOW_PLAYING notifies only when the value changed.
- N13 LED frames go only to links that have subscribed, tracked per connection from CCCD writes and cleared on connect
  and disconnect (the library's BLE2902 keeps one shared flag, which outlives a link). At most one frame per
  `FRAME_INTERVAL_MS` = 100 ms, multiplied by the number of subscribed links, so the total stays at 10 notifications
  per second. An unchanged frame is sent again only after 1000 ms, and a new subscriber gets one at the next slot.
  None are sent while an update is active, to a link whose stack reports congestion, or to a link whose MTU is below 28.
  Frames are dropped, never queued.
- N14 Sleep timer states: 0 off, 1 running, 2 fading, 3 asleep. When a running timer ends, the badge pauses playback if
  it is playing and enters fading: the LED output is scaled linearly to 0 over 5000 ms, then asleep: LEDs off. Seconds
  left is ceil(remaining ms / 1000) while running and 0 otherwise; minutes set is 0 only when off.
- N15 Waking: while fading or asleep, any debounced pad press, any valid COMMAND, or an accepted SETTINGS write turns the
  timer off and the LEDs back on. The press or command also does its normal job. So does playback starting again after
  the badge has seen it stopped, so music never plays with dead lights. None of these stop a *running* timer; only
  `26` does.
- N16 The fade is applied to the finished frame in the sketch, not in the renderer. It never applies to the OTA picture
  (U3). The timer is not saved, uses only uint32 differences of millis(), and is wrap-safe.
- N17 PLAYER notifies when the capabilities, sleep state or minutes set change, when the timer is restarted, and every
  60 s while the timer runs. Apps count down locally between notifications. Reads always return the current value.
- N18 Handles: PLAYER, NOW_PLAYING and LED_FRAME take 3 each. Used 18 + 9 = 27; the service allocates 40.

## Client behaviour

- N19 The three UUIDs are in the app's discovery list (gotcha 4). The app decides whether PLAYER exists from the
  discovered services, not from the text of a read error.
- N20 The client asks for a larger MTU before it subscribes to NOW_PLAYING or LED_FRAME (needed on Android).
- N21 Clients subscribe to LED_FRAME only while a live meter is visible.

## Test vectors (C++, Dart and Python must all reproduce these)

- NV1 PLAYER, caps 0x1F, timer off = `01 1F 00 00 00 00 00 00 00`
- NV2 PLAYER, caps 0x1F, running, 1800 s left, 30 min = `01 1F 00 00 00 01 08 07 1E`
- NV3 PLAYER decode: NV2 + `AA` = the NV2 values; 8 bytes = rejected; NV1 with byte 0 = `00` = rejected; caps bytes
  `1F 00 00 80` = 0x8000001F.
- NV4 NOW_PLAYING empty = `01 00 00 00 00 00 00 00`
- NV5 NOW_PLAYING title "Déjà Vu", artist "CSNY", no album, 252000 ms =
  `01 60 D8 03 00 09 04 00 44 C3 A9 6A C3 A0 20 56 75 43 53 4E 59`; without its last byte = rejected.
- NV6 LED_FRAME, pixel i = (i, 2i, 3i) =
  `08 00 00 00 01 02 03 02 04 06 03 06 09 04 08 0C 05 0A 0F 06 0C 12 07 0E 15`; 24 bytes = rejected.
- NV7 Commands: play/pause `20`, next `21`, previous `22`, mute `23`, volume 64 `24 40`, volume 200 encodes as
  `24 7F`, sleep 30 `25 1E`, sleep 999 encodes as `25 F0`, cancel `26`.
- NV8 Text cut (C++ only; the badge does it): with limit 5, "abcdé" (6 bytes) -> "abcd"; "abcé" -> "abcé"; `61 FF 62`
  -> "a?b"; `61 0A 62` -> "a b"; `E2 82` -> "??"; `ED A0 80` -> "???"; `C0 AF` -> "??"; an emoji (4 bytes) after "ab"
  -> "ab".

## Amendments after review (2026-12-22, GPT-6; these override anything above that disagrees)

- NA1 (N1, N12, N13) The library's `BLECharacteristic::notify()` sends to every connected peer when one shared CCCD
  flag is on, so an unpaired link could receive track titles. The three new characteristics never use it. The badge
  keeps one record per connection (connection id, MTU, congested, subscriptions) under a mutex, fed by a custom GATTS
  event handler (connect, disconnect, MTU, congestion, 2-byte CCCD writes), and sends to each subscribed link itself.
  The stack accepts a CCCD write for an encrypted characteristic only on an encrypted link, so a subscription proves
  encryption. A record is reset on connect and on disconnect.
- NA2 (N5) Notifications are cut by the badge to that link's MTU-3; the lengths in the header stay the full ones, which
  is how a client sees the cut. A new subscriber to PLAYER or NOW_PLAYING gets the current value at once. A send the
  stack refuses, or one due while a link is congested, stays pending and is retried, at most once per 100 ms.
- NA3 (N5) A read of NOW_PLAYING returns the value padded with zeros to 180 bytes (extra bytes are ignored). The value
  is copied into the characteristic only in the read callback at offset 0, so a long read is one snapshot, and the
  constant length keeps the library's shared read offset inside the buffer when two phones read at once. Such a pair
  of overlapping long reads can still mix; it needs two phones both at an MTU below 184, and a re-read fixes it.
- NA4 (N11) Batching is a best-effort heuristic: the library reports no response id and no end marker. Bluedroid
  delivers the attributes of one response back to back. A batch also ends as soon as all four attributes are seen, and
  a repeated attribute ends the batch before it (kept for publishing) rather than discarding it, so repeats cannot
  block publishing. If two batches finish between two `loop()` passes, only the newer is published. An attribute that
  arrives more than 200 ms late starts a new, mostly empty batch; accepted.
- NA5 (N12) Disconnecting empties both the staging record and the finished batch. In addition `loop()` publishes the
  empty state whenever no A2DP source is connected, so a late attribute cannot bring old text back.
- NA6 (N13) One frame slot per 100 ms for the whole badge, given to subscribed links in turn. Each link has its own
  last-sent frame and time. A link that is blocked or has nothing new is skipped without using the slot.
- NA7 (N14, N15) If the source never stopped after the pause, the badge sends pause once more when the fade ends. It
  stays dark even if the music goes on: at bedtime, lights coming back would be worse. A touch or a command wakes it.
  *Rejected:* cancelling sleep when a pause is ignored. N15's playback rule therefore reads: playback that starts again
  after `loop()` has seen it stopped wakes the badge.
- NA8 (N15) *Rejected:* latching stop/play edges inside one loop pass. A stop shorter than one pass is a blip, not a
  person starting music.
- NA9 (N4, N8, N15) Order: wake first, then run the command, so `25 1E` while asleep starts a timer. Only a command that
  parses and is taken from the queue wakes the badge; `25 00`, unknown bytes, wrong lengths and dropped commands do not.
- NA10 (N9) *Rejected:* one rate limit shared with the pads. The limits cover BLE commands; pads are bounded by fingers
  and keep their timing, and the timer's pause is a single command. The library blocks `loop()` for 100 ms on each
  transport command, as it already does for the pads.
- NA11 (N10) While an update is active, `21` and `22` are ignored, because a skip can start playback. Checked when the
  command runs, so commands queued before the update are covered. The pads are unchanged.
- NA12 (N4) Apps build commands with shared encoders that clamp before narrowing to a byte, and the fake badge records
  the whole payload.
- NA13 (N20) If the MTU cannot be raised, NOW_PLAYING still works through reads, and LED_FRAME stays silent.

Code review findings (2026-12-22, GPT-6):

- NA14 (NA2) The stack can accept a notification and report its failure later (ESP_GATTS_CONF_EVT). A PLAYER or
  NOW_PLAYING value that failed this way becomes pending again. LED frames are not: the next one replaces them.
- NA15 (NA5) Attributes that arrive within 1000 ms after the source disconnected, with no new source connected, are
  dropped, so they cannot be shown for the next source. Later ones are kept, because a new source's metadata channel can
  come up before its audio does.
- NA16 (N17) A timer restarted within its first second leaves the PLAYER bytes unchanged; it still notifies.
- NA17 (NA3) A second review (Gemini 4) read NA3 as broken because the read callback did not check the offset. Arduino core
  2.0.12 calls onRead only for the first part of a read (`is_long` false), and later parts come from the same copy, so
  no splice could happen. The callback now also checks for itself, so NA3 does not rest on the library.
- NA18 (N15, NA7) Accepted by the coordinator: a settings write or restarted music wakes the badge, and it stays dark
  when the source ignores the pause.

Found on a Pixel 8 with Android 17 (2026-12-27):

- NA19 (N5, N11) Android never sends an empty title. When there is no player, or the player gave no title, it sends a
  placeholder, with an empty artist and album unless the player gave those (AOSP `audio_util/helpers`,
  `Metadata.useDefaults`, `Util.empty_data`). The placeholder is exactly `Not Provided`, except that Android 14 and 15
  use the phone's language for a player without a title (string `not_provided`, 75 texts, at most 60 bytes, so the
  badge never cuts one).
  - **Apps** treat a title that equals one of these texts, whole and case-sensitive, as empty when artist and album are
    both empty. The duration does not matter: a player can give it without a title. With an artist or an album the
    title is kept, and so is a longer title that contains the text.
  - **The badge** passes on what the source sent, and so does `badgectl.py`. The badge shows no track text itself, apps
    need the rule anyway for older firmware, and a changed list then needs no firmware update.
- NA20 (N8, N10) A log line for transport. ESP-IDF returns "ok" once a pass-through command is queued, and drops it later
  without a word when it does not have the phone down as an AVRCP target or as connected. So when a phone does not react,
  the badge could not say whether it had sent anything. It now prints one line for each play, pause, next and previous,
  from a pad, the app or the sleep timer:
  - Example: `[avrc] pause 0x46, channel up, phone features 0x25b; press queued, accepted (9) after 12 ms; release queued,
    accepted (9) after 9 ms`. The features are ESP-IDF's mask; bit 0 = the phone is a target, 0 = never told.
  - A part can also be `failed: <esp_err_t>`, `not sent` (the press failed), or `queued, no answer` after 1000 ms, or
    when the next command starts first.
  - `[avrc] <key> not sent: no audio source` or `update running` when the badge itself refuses it.
  - Callbacks only note the answer; `loop()` prints. What is sent, and when, is unchanged (label 0, 100 ms apart).
- NV9 (NA19, apps only) `01 00 00 00 00 0C 00 00 4E 6F 74 20 50 72 6F 76 69 64 65 64` decodes to the title
  "Not Provided"; under NA19 it is the empty state of N5.
