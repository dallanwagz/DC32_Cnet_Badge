# Fony Bitman badge: handoff for the next team

The Fony Bitman (DEF CON 32, by CompuNet) is an ESP32 Bluetooth speaker badge. It plays audio over Classic
Bluetooth (A2DP) and drives an 8-pixel LED meter. It has six touch pads and a cassette SAO. Since December 2026 it
also has:

- a BLE settings service with a pairing gate,
- idle LED animations,
- an iPhone/Android app (Flutter),
- a Mac command-line tool,
- firmware updates over BLE from the app (OTA), with automatic rollback.

This document covers the hardware, firmware, BLE contract, app, tools, tests and known pitfalls. The exact byte
layouts and behaviour rules are in the specs it links to. **The specs are the contract. Change them first, then
the code.**

## 1. Where things are

| Path | What |
|---|---|
| `Software/DC32_Cnet_Badge/` | Firmware (Arduino sketch plus plain C++ modules) |
| `Software/led_fx_tests/` | Specs (`SPEC*.md`) and host tests (C++, run on a computer) |
| `Software/badge_app/` | Phone app (Flutter; iOS tested, Android builds) |
| `Software/tools/badgectl.py` | Mac/PC command-line tool over BLE |
| `Software/tools/bundle_firmware.sh` | Builds a firmware release and bundles it into the app |
| `Hardware/` | KiCad projects: main badge, Cassette SAO, Drear Jeebus SAO (PDFs alongside) |
| `Docs/` | Assembly photos, SAO notes, original programming notes |

**Branches (fork `dallanwagz/DC32_Cnet_Badge`):**

- `main` has the LED overhaul (PR #3).
- `idle-animations` holds all the newer work, stacked on top: `ble-settings` (BLE settings, app, badgectl), then
  idle animations and protocol v2, then OTA. It is pushed but not merged; open a PR to main when ready.
- PR #4 (a comment cleanup) is open.
- The last OTA link fix (G15: longer supervision timeout), disconnect-reason logging and clearer app errors are
  committed together with this document.

## 2. Day one: build, flash, test

### Toolchain (pinned; do not upgrade casually)

- **ESP32 Arduino core 2.0.12** (ESP-IDF 4.4). Later cores have weaker Bluetooth signal on this board, and nothing
  has been tested on 3.x.
- **ESP32-A2DP 1.7.4.** The tag's `library.properties` says 1.7.3; that is upstream's mistake. Versions 1.8 and
  later removed `set_pin_config()` and will not compile.
- **Adafruit NeoPixel 1.12.0.**
- **Partition scheme `min_spiffs`:** two 1.9 MB app slots, needed for OTA.

One way to keep this pinned toolchain apart from any other Arduino setup (what we used):

```sh
B=~/.arduino-badge; mkdir -p $B/{data,downloads,user}
cat > $B/arduino-cli.yaml <<EOF
directories: { data: $B/data, downloads: $B/downloads, user: $B/user }
board_manager: { additional_urls: [https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json] }
library: { enable_unsafe_install: true }
EOF
A="arduino-cli --config-file $B/arduino-cli.yaml"
$A core update-index && $A core install esp32:esp32@2.0.12
$A lib install "Adafruit NeoPixel@1.12.0"
$A lib install --git-url https://github.com/pschatzmann/ESP32-A2DP.git#v1.7.4
```

### Build and flash over USB

The badge's ESP32 board has a CH340C USB serial chip (`/dev/cu.usbserial-*` on a Mac).

```sh
FQBN=esp32:esp32:esp32:PartitionScheme=min_spiffs
$A compile --fqbn $FQBN --build-path /tmp/badge-build Software/DC32_Cnet_Badge
$A upload  --fqbn $FQBN --input-dir /tmp/badge-build -p /dev/cu.usbserial-XXXX Software/DC32_Cnet_Badge
```

- **Settings and pairings survive a flash.** NVS stays at 0x9000 in both partition layouts.
- **Serial console:** 921600 baud. Opening the port with DTR/RTS asserted resets the board, so open it with both
  low if you don't want a reset.
- **Debug line, twice a second:** audio state, volume, raw pad readings, LED mode, BLE links, pairing window,
  bond count, OTA state, image state, firmware version, and the audio callback's cost since the last line
  (`cb:<longest>/<average>us/<largest call>B x<calls> bands:<analysis on>`) and the band analysis's in `loop()`
  (`an:<longest>/<average>us x<blocks> q:<most blocks waiting> drop:<blocks lost>`). Lines starting `[ble]` and `[ota]` are event logs.
  Set `DEBUG_SERIAL 0` to silence them.

### Host tests (about 2050 checks, all must pass)

`Software/led_fx_tests/run_host_tests.sh` builds and runs all fourteen suites in parallel. By hand:

```sh
cd Software/led_fx_tests; S=../DC32_Cnet_Badge
for t in test_t1 test_t2 test_c acceptance_test test_s acceptance_ble_test acceptance_idle_test acceptance_ota_test test_bands test_modes test_p test_v3 test_pair test_pads; do
  clang++ -std=c++11 -O1 -fsanitize=address,undefined -I$S $t.cpp $S/led_fx.cpp $S/audio_bands.cpp $S/badge_settings.cpp $S/badge_ota.cpp $S/badge_player.cpp $S/badge_pair.cpp $S/badge_pads.cpp -o /tmp/$t && /tmp/$t | tail -1
done
cd ../badge_app && flutter analyze && flutter test        # 681 app tests
cd ../tools && ./badgectl.py selftest                     # protocol vectors
```

### App

- **Run:** `cd Software/badge_app && flutter run`. On a real iPhone, prefer release builds; see section 9, gotchas
  1 and 2.
- **iOS identity:** bundle id `com.dallanwagz.fonyBitman`, team `TLYZS5M3LM`. The Android applicationId is
  `com.dallanwagz.fony_bitman`.
- **iOS 15+ only.** BLE is through `flutter_reactive_ble` 5.6.0, and `shared_preferences` keeps the remembered badge and the presets; `wakelock_plus` keeps the screen on during an update.

## 3. Hardware

| Function | Detail |
|---|---|
| MCU | ESP32-WROOM-32 dev board (USB-C, CH340C), 4 MB flash, dual core, Bluetooth Classic + BLE |
| Audio | A2DP sink, then I2S to a MAX98357 amplifier, two speakers (mono, redundant). BCK GPIO27, WS GPIO26, DOUT GPIO25 |
| GPIO34 | Tied to GPIO25 on the PCB; the old firmware faked a VU meter from it. Unused now: levels come from the decoded audio |
| LEDs | Two 8-pixel NeoPixel sticks **wired in parallel** on GPIO16, so there are only **8 logical pixels** and both sticks mirror them. Physical pixel 0 is at the top, so a bar growing upward writes `NUMPIXELS-1-i` |
| LED power | Every pixel must keep r+g+b ≤ 255 (rule R1, enforced in tests). All 16 LEDs run from the badge supply |
| Touch pads | Capacitive, ESP32 touch channels: Play GPIO4 (T0), Rwd GPIO33 (T8), Fwd GPIO15 (T3), VDn GPIO12 (T5), VUp GPIO13 (T4), Mute GPIO14 (T6). A pad counts as touched when the reading is below its threshold (default 20, plus 3 hysteresis). Thresholds can be tuned over BLE (`badgectl.py pads`) |
| Cassette SAO | Three LEDs stepped like a spinning cassette while audio plays: GPIO23/22/21 (C/B/A) |
| Power | Switch selects battery or USB; USB charges the battery; the charge module's gauge LEDs show through the front |
| Schematics | `Hardware/DC32_Cnet_Badge_Main/*.kicad_sch` and the PDF |

**Pad controls.** What a pad does is configurable since `SPEC-PADS.md`: each pad has a tap and a hold action, set in the app
(Device > Touch pads) or with `badgectl.py pads set`. These are the defaults, which a reset to factory settings restores:

| Pad and action | Default effect | Configurable |
|---|---|---|
| Play tap | Play/pause | yes, but to nothing that repeats |
| **Play held 3 s** | Open the 60 s BLE pairing window (blue pulse); green flash when a phone bonds | **no, fixed in the firmware** |
| Fwd/Rwd tap | Next/previous track | yes |
| Fwd/Rwd held 0.8 s, music playing | Next/previous LED mode | yes |
| Fwd/Rwd held 0.8 s, no music | Next/previous idle animation | yes (one action with the row above, "next/previous look") |
| VUp/VDn | Volume (repeats while held) | yes |
| Mute | Mute toggle | yes; a hold can be added |
| **Rwd and Mute held together 10 s** | Forget all phones, without app or computer (below) | **no, fixed in the firmware** |

- **Other actions:** next/previous music mode or idle animation whatever plays, brighter, darker, lights off/on (not saved),
  30 min sleep timer/cancel, nothing.
- **Fixed:** volume and brightness as a tap repeat (at the press, after 600 ms, then every 250 ms), so such a pad has no hold.
  With a hold action a tap acts on release, without one at the press. The hold time is 0.8 s, for Play 3 s.
  The 10 ms scan, 30 ms debounce and thresholds are not part of the map.
- The badge corrects a map that breaks these rules (PM6), and its dispatcher ignores the map for Play's hold.
- **Way out when no phone can pair or connect (`SPEC-PADS.md` PF, firmware 18):** hold Rwd and Mute together for 10 s, pressed within a second of each other,
  no other pad touched. A red bar runs out; all white means the badge is forgetting; three white flashes mean done. Letting go early shows amber and changes nothing. Red blinking
  means refused (an update runs) or not finished (the next start tries again). Then forget FONY BITMAN on the phone, hold Play for 3 s and pair again.
  It runs the same code as command `02` and goes on after a power cut.

## 4. Firmware architecture

| File | Role | Host-tested |
|---|---|---|
| `DC32_Cnet_Badge.ino` | Sketch: setup/loop, pads, audio callbacks, BLE GATT server, settings persistence, LEDs out | no (hardware) |
| `led_fx.h/.cpp` | LED renderer: music modes (gradient, classic, rainbow, comets, spectrum, bass pulse, mirror), 8 idle animations, overlays, pairing and link pictures. Pure C++ | yes |
| `audio_bands.h/.cpp` | 8-band spectrum of the decoded audio, fixed point (`SPEC.md` F1..F12, Y1..Y18). The A2DP callback only queues audio, `loop()` analyses it, and only while a band mode is showing. Pure C++ | yes |
| `badge_pads.h/.cpp` | The pad map: actions, defaults, correction, and the dispatcher from presses to actions (`SPEC-PADS.md`). Pure C++ | yes |
| `badge_settings.h/.cpp` | Settings blob encode/decode (v4; v1 to v3 accepted), STATUS/PADS encoders, pairing gate. Pure C++ | yes |
| `badge_ota.h/.cpp` | OTA transfer state machine and SHA-256. Pure C++ behind an `OtaFlash` interface | yes |
| `ota_service.h/.cpp` | ESP-IDF glue: OTA characteristics, OTA task, health check and rollback, LED progress | no (hardware) |
| `badge_player.h/.cpp` | Player link: command queue, now-playing batching, frame scheduling, sleep timer. Pure C++ | yes |
| `player_service.h/.cpp` | BLE glue for the player link: per-connection subscriptions and sends | no (hardware) |
| `badge_pair.h/.cpp` | One-step audio pairing: when the audio key may be offered, AUDIO_LINK, the page's limits. Pure C++ | yes |
| `pair_service.h/.cpp` | Its Bluedroid glue: key distribution, Classic scan and bonds, `[pair]` log | no (hardware) |
| `fw_version.h` | `FW_BUILD` (release number, only goes up) and `FW_VERSION` | n/a |

**Threads and the rules between them:**

- **`loop()` (core 1):** pads, the band analysis (one 256-frame block per pass), LED frames at 50 fps, settings saves, BLE bookkeeping, the health check.
- **Bluetooth task (Bluedroid):** A2DP data callback (peak and bass handed over under a portMUX, audio for the band analysis through a lock-free queue) and the GATT callbacks.
  **Callbacks never touch the renderer, Preferences, NeoPixels or the A2DP sink.** They copy into portMUX- or
  atomic-guarded variables that `loop()` picks up (rule I14).
- **OTA task:** owns every flash call during an update, fed by a bounded queue from the GATT callbacks (G2).
- **Renderer:** deterministic and wrap-safe on time (rules R3, R4), driven only by `render(Inputs)`. The display
  order is D5 in `SPEC-IDLE.md`, first match wins:

  > two-pad hold > bonded flash > pairing pulse > link flash > volume/mute/mode overlay > muted > idle animation > music mode

  The OTA progress picture overrides all of these but the two-pad hold.
- **Settings:** three blobs in Preferences (namespace `ledfx`), saved 2 s after the last change: `settings` (20-byte v2) and
  `settings3` (36-byte v3), which older firmware can still read after a rollback, and `settings4` (48-byte v4, with the pad
  map). On load the older form wins for the fields it has (`SPEC-V3.md` B32, `SPEC-PADS.md` PS3). A stored 16-byte v1 blob still loads.
- **Dim when idle** (`SPEC-V3.md` Z): scales only the idle animation; pads, playback, commands, settings writes and a
  phone connecting wake it. PLAYER byte 9 tells the app when it has faded to off. The sleep timer scales the finished frame, so it ranks above.
- **Lights off with a pad** (`SPEC-PADS.md` PM9): the same scale, 0. It ends with the same action, any accepted settings write, a reset, or
  the pairing window, and does not survive a restart.

**Budgets as of build 6:**

- **Flash:** about 1.15 MB of 1.9 MB per slot (58%).
- **RAM:** about 40 KB globals; earlier measurement while streaming with BLE connected: heap low-water about
  107 KB.
- **BLE:** Bluedroid allows 3 links (`CONFIG_BTDM_CTRL_BLE_MAX_CONN=3`). The service was created with 40 attribute
  handles, 27 used; raise that before running out.

## 5. BLE contract

One primary service, `3be38360-8c57-4f88-8836-1d8f82cade6e`, advertised every 500 ms with the name
`FONY BITMAN`. All multi-byte values are little-endian. Protocol version 2.

| Char (…`-8c57-4f88-8836-1d8f82cade6e`) | Name | Props | Security | Size | Spec |
|---|---|---|---|---|---|
| `3be38361` | STATUS | read, notify | open | 10 B | SPEC-BLE P3 + SPEC-IDLE Q2 |
| `3be38362` | SETTINGS | read, write | encrypted | 48 B (16 B v1, 20 B v2 and 36 B v3 accepted on write) | SPEC-BLE P4 + SPEC-IDLE Q1 + SPEC-V3 V1 + SPEC-PADS PS1 |
| `3be38363` | PADS | read, notify | encrypted | 13 B | SPEC-BLE P5 |
| `3be38364` | COMMAND | write | encrypted | 1-2 B: `01` reset settings, `02` forget all phones, `20`..`26` player, `27` call this phone for sound | SPEC-BLE P6, SPEC-PLAYER N4, SPEC-PAIR K10 |
| `3be38365` | INFO | read | open | 40 B (build, slot, image state, OTA state, version) | SPEC-OTA T1 |
| `3be38366` | OTA_CONTROL | read, write, notify | encrypted | commands in, 6 B status out | SPEC-OTA T2/T4, G3 |
| `3be38367` | OTA_DATA | write without response | encrypted | offset + up to 508 B | SPEC-OTA T3, G2 |
| `3be38368` | PLAYER | read, notify | open | 11 B: capability bits, sleep timer, lights resting or switched off, count of settings changed with pads | SPEC-PLAYER N2, N3, SPEC-V3 VA12, SPEC-PADS PS5 |
| `3be38369` | NOW_PLAYING | read, notify | encrypted | 8..180 B: duration, title, artist, album | SPEC-PLAYER N5 |
| `3be3836a` | LED_FRAME | notify | encrypted | 25 B: the 8 pixels shown, at most 10 per second | SPEC-PLAYER N7, N13 |
| `3be3836b` | AUDIO_LINK | read, notify | encrypted | 6 B: this phone's audio key, audio, the badge's call | SPEC-PAIR K8 |

**Pairing and security:**

- LE Secure Connections, Just Works, bonding.
- New phones can pair only while the 60 s pairing window is open (Play held 3 s). Bonded phones reconnect any
  time.
- A link that isn't encrypted within 30 s is dropped.
- Encrypted characteristics trigger pairing on first access.
- **One-step audio pairing (SPEC-PAIR, not yet proven on hardware):** the first phone to pair inside the window, on a badge that
  holds no Classic bond, also gets its audio key from that pairing (CTKD). A second phone pairs for music in its settings, as before.
  "Forget all phones" removes the bonds of both kinds. The offer writes `bte_appl_cfg` of the pinned SDK: after any core
  upgrade, check the log for `[pair]` saying the feature is on, and SPEC-PAIR F1 to F5 against the new source.
- Classic pairing (choosing the badge in Bluetooth settings) is not behind the window. It never was.

**Test vectors** (P7, W1–W5) exist for every encoding. The C++, Dart and Python implementations must all reproduce
them. If you change the protocol, add vectors first.

**Extending the protocol:**

- **New setting:** append bytes, bump the version (v5), and keep taking older lengths, which change only the fields
  they carry (`mergeSettings`). Clients write in the version they read, because older firmware drops others. New fields
  go into a new blob (`settings5`); the older ones keep their forms, or a rollback loses them. Update the three implementations (`badge_settings.cpp`, `protocol.dart`, `badgectl.py`) and the vectors.
- **New feature:** give it the next capability bit in PLAYER (SPEC-PLAYER N3), so apps need not guess from the
  build number.
- **New characteristic:** add its UUID in `badge_link.dart` `connect()` → `servicesWithCharacteristicsToDiscover`,
  or iOS will never discover it (gotcha 4). Raise the service handle count too.
- **GATT changes and iPhones:** the badge sends Service Changed to bonded phones automatically. An iPhone that
  still has a stale table needs Forget This Device plus pairing again; the app explains this when INFO is missing.

## 6. Firmware updates (OTA)

**User flow:** app → Settings → Badge firmware → Update. Takes about 1.5–2.5 min for 1.16 MB.

**The sequence (`SPEC-OTA.md`, with amendments G1–G22):**

1. BEGIN carries size, SHA-256 and build. It's refused while music plays, if the size is wrong, if the link isn't
   encrypted, or if the running image isn't yet valid.
2. The badge asks for a 6 s supervision timeout. It erases each 4 KB sector just before writing it,
   and only after the phone has acknowledged everything the badge sent (G22, 300 ms at most per sector).
3. DATA chunks are each up to MTU−7 bytes. The phone keeps at most 8 chunks unacknowledged.
4. END triggers verification: hash of what was received, ESP-IDF's image check, re-read and hash of the flash.
   Only then does the badge switch its boot slot and restart.
5. The new image runs **on probation**. It's kept only when BLE is up and 30 s healthy **and** the app has
   reconnected and sent CONFIRM. Otherwise it rolls back to the previous image: after 90 s without BLE health, or
   10 min without CONFIRM.

**Verified on hardware:**

- Full updates 2→3 and 3→6.
- Rollback of an unconfirmed build 7 back to 6, exactly 10 minutes after boot.
- Settings and bonds survive.

**Not yet tested on hardware:**

- Power cut mid-transfer.
- BEGIN while music plays (unit-tested only).
- A second phone during an update.

**Making a release:**

1. Run `Software/tools/bundle_firmware.sh` (next build number) or `bundle_firmware.sh N`. It rewrites
   `fw_version.h`, builds, and writes `badge_app/assets/firmware/badge.{bin,json}`. Those two files are gitignored
   build products.
2. Build the app and ship it. The app offers the update when its bundled build is newer than the badge's.
3. From a Mac: `badgectl.py ota Software/badge_app/assets/firmware/badge.bin`. It reads the `.json` next to the
   `.bin`.

**Trust model:** unsigned. Any bonded phone can install any image (G1). Signed firmware would be a separate
project.

## 7. The app (`Software/badge_app`)

Behaviour rules: `Software/led_fx_tests/SPEC-APP.md`. Look: `Docs/app-design/DESIGN.md`.

| File | What |
|---|---|
| `lib/protocol.dart` | Pure Dart protocol: UUIDs, `BadgeSettings` (v4; reads and writes v1 to v3), `BadgeStatus`, `PadReadings`, limits table, OTA packets, `BadgeInfo`, `OtaStatus`, `FirmwareManifest` |
| `lib/badge_link.dart` | `BadgeLink` interface; `ReactiveBleBadgeLink` (real); `FakeBadgeLink` (in-memory badge, including a simulated OTA target) for tests |
| `lib/ota_updater.dart` | The update sequence (independent of the UI, tested with the fake) |
| `lib/app/` | State without widgets: `BadgeController` (connect, reconnect, commands), `SettingsSync` (coalesced writes), `PlayerSync` (volume, transport, sleep timer, live LED frames), presets, palettes, storage, pad calibration, `SoundConnect` (the sound without the phone's settings, SPEC-PAIR; native: `SoundBridge.swift`, `SoundConnector.kt`), and `phone_access.dart` (Bluetooth permission and system pages; the native half is `MainActivity.kt` and `AppDelegate.swift`) |
| `lib/ui/` | Design system from `Docs/app-design/DESIGN.md`: tokens, components, sliders, the badge illustration (drawn in code, board millimetres), LED views and the LED preview |
| `lib/screens/` | Connect, the first-run sound step (`sound_screen.dart`, also the prompt on Live), Live, Studio (palette and its editor, music, idle, presets), Device (pads, volume step, phones, firmware, reset) and the update screen |
| `test/` | Protocol vectors, link, screens, player, palettes, updater, phone and background, sound connection, one-step pairing, pad map, small screens, icon files (681 tests); `SCREENSHOTS=<dir> flutter test test/screenshots_test.dart` renders every screen |
| `tool/` | `make_icons.py` draws the icon in every size; `check_android_release.sh` checks a release APK |

Build, test and release steps are in `Software/badge_app/README.md`.

**Store readiness (SPEC-APP section SR):**

- **Permissions:** `flutter_reactive_ble` never asks for any. The app asks itself on Android, and only when the person
  taps. Android 12+ asks for "nearby devices"; Android 7 to 11 ask for location.
- **Manifest:** RxAndroidBle adds location permissions without a limit. The manifest removes them, so Android 12+ shows
  no location permission. Run `tool/check_android_release.sh` after updating the BLE library.
- **Bluetooth off, not allowed or unsupported:** each has its own state on Connect, which opens at once.
- **Background:** the app has no background Bluetooth. It sends what was already done, disconnects, and reconnects on
  return. Updates and pairing keep their link.
- **Signing:** `android/key.properties` holds the upload key; without it release builds use the debug key.

**Building and installing on an iPhone from the command line:**

```sh
cd Software/badge_app && flutter build ios --release
xcrun devicectl device install app --device <devicectl id> build/ios/iphoneos/Runner.app
```

- **Install only, don't launch from the Mac** (gotcha 2).
- **Signing:** needs an Apple Development certificate for team TLYZS5M3LM. Flutter refuses to sign without one.
  Create it once with `xcodebuild … -allowProvisioningUpdates DEVELOPMENT_TEAM=TLYZS5M3LM build`.
- **Alternative:** the owner's `whalenet` repo has `scripts/xcode/ios-build.sh`, which builds a pushed branch,
  signs and installs.

## 8. badgectl (`Software/tools/badgectl.py`)

A `uv run` script using `bleak`.

| Command | Does |
|---|---|
| `player`, `page` | Capabilities, sleep timer and sound connection; the badge calls this computer once (SPEC-PAIR K10) |
| `status`, `get`, `set name=value…` | Read status, read all settings, change settings |
| `mode rainbow`, `idle twinkle` | Choose the music mode or the idle animation |
| `set palette=ff0000,ffaa00 beat-flash=on dim-after=10 dim-level=0` | Palette (or `off`), beat flash, dim when idle |
| `pads` | Live touch readings, for tuning thresholds |
| `pads map`, `pads set fwd.hold next-mode`, `pads defaults` | Show, change or restore what the pads do |
| `reset`, `forget` | Reset settings; forget all paired phones |
| `play`, `next`, `prev`, `mute`, `vol 64` | Transport and volume |
| `now`, `frames` | The current track; live LED colours |
| `sleep 30`, `sleep off`, `player` | Sleep timer; what the badge supports |
| `info` | Firmware version and update state |
| `ota FILE.bin` | Install a firmware image |
| `selftest` | Check against the protocol vectors, no badge needed |

The first use pairs: hold Play for 3 s first.

## 9. Gotchas we hit (read these before debugging)

1. **The app must call `WidgetsFlutterBinding.ensureInitialized()` before creating the BLE link.**
   `FlutterReactiveBle` talks to the platform when it's constructed. Without the call, release builds show a blank
   screen and never ask for Bluetooth permission. Fixed in `main.dart`; don't move the link creation earlier.
2. **Don't launch debug builds on the iPhone from the Mac (`flutter run`, `devicectl … launch`).** When the
   debugger fails to attach (common on iOS 27), the app process stays frozen. iOS then shows a white screen for
   every later launch, even of new installs, until the phone restarts. Install from the Mac; open the app by hand.
3. **After a USB flash, BLE sometimes didn't advertise until one more reset.** The stack reported "advertising
   started", but nothing was on air. This wasn't seen after OTA restarts. If the app can't find the badge after a
   flash, power-cycle the badge. Root cause unknown.
4. **List every characteristic in `connectToDevice(servicesWithCharacteristicsToDiscover:)`.** iOS discovers only
   those. Missing ones look exactly like "the badge doesn't have it".
5. **Arduino-ESP32's BLE library sends a write response *before* `onWrite()` runs.** Write responses are not
   acknowledgements of your processing. OTA therefore uses its own acknowledgements (G2).
6. **Flash writes and erases starve Bluetooth.** A 3 s up-front erase made the iPhone drop the link. Use
   incremental erase (`OTA_WITH_SEQUENTIAL_WRITES`, G14) and a long supervision timeout (G15), and never do large
   flash work in a BLE callback. **Even one 4 KB erase can kill the link** if it begins while a notification of the
   badge is still unacknowledged: chunks stop, and 6 s later the link is down with reason 0x08. That was
   behind most drops of builds 11 to 18: 26 of 47 test transfers were lost without the wait of G22 and 1 of 48 with
   it, and that one was of another, rarer kind (H26). So send, wait for the acknowledgement, then erase. The log line
   `[ota] erases: …` at the end of a transfer shows the waits; many "given up" mean packets that never left the badge.
7. **This Mac couldn't see the badge's adverts at all late in the project** (the phone could). We couldn't fix
   it: the Mac held no pairing, and toggling Bluetooth didn't help. `badgectl` worked earlier the same week. Use
   another computer or the app if you hit this.
8. **Use NimBLE? No.** It cannot coexist with Bluedroid Classic, which A2DP needs.
9. **The status the app reads must be fresh after every chunk** (G13). A stale count at the last partial
   notification group made the app time out at 96%.
10. **`SCANNER`/`BREATHE` (rules R9/R10) are retired.** Idle animations replaced them; old tests were amended or
    removed with the rule that replaced them.

## 10. How we worked (keep doing this)

1. **Spec first, with numbered rules.** Each feature has a SPEC file whose rules carry IDs (R, C, D, E, Q, T, G…).
   Review findings become dated amendments, not silent edits.
2. **A second model reviews the spec before coding.** GPT-6 found real gaps every time: RNG coupling, flow
   control, rollback baseline, GATT cache.
3. **Independent acceptance tests.** They're written from the spec alone, without seeing the code. They caught
   implementation bugs the author's own tests missed.
4. **Hardware tests close the loop.** Every OTA fix in G13–G15 came from watching the serial log during a real
   update.
5. **Pure logic stays pure C++ or Dart behind interfaces,** so it's tested in milliseconds on a computer. Only thin
   glue touches ESP-IDF or CoreBluetooth.

## 11. Constraints for new features (do not break these)

- **R1 power cap:** r+g+b ≤ 255 per pixel, in every state. Only 8 logical pixels; no stereo or left/right effects
  without a hardware change.
- **Renderer:** deterministic, wrap-safe (uint32 millis), no allocation, writes all pixels every frame.
- **Threads:** BLE and A2DP callbacks hand off to `loop()` or the OTA task. No flash, NeoPixel or renderer calls
  in callbacks.
- **Audio first:** BLE features must not cause audio dropouts. A2DP plus BLE coexistence was measured with no
  dropouts at 500 ms advertising; re-measure if you add heavy BLE traffic.
- **Flash:** stay well under 1.9 MB per slot (OTA needs two). **RAM:** watch heap low-water while streaming.
- **Compatibility:** keep decoding older settings blobs, add test vectors for every format change, and keep the
  three implementations in step.
- **OTA safety:** never mark an image valid outside the health check; never commit before full verification;
  keep CONFIRM in the app's update flow.

## 12. Ideas the current contracts already support

- **More idle animations:** add to `IdleAnim` and `drawIdle()` with exact integer rules (follow E3–E9), and add
  names in the app and badgectl. Protocol limit: `idleAnim` 0..N, with cycle as N+1.
- **Clock-based quiet hours:** the app sets the time on connect; needs a new command or characteristic. Note the
  badge has no RTC.
- **Badge-to-badge effects over BLE advertising:** link budget and coexistence need measuring.
- **Equaliser or bass boost:** the audio path passes through `audioLevelReader`; DSP costs CPU in the Bluetooth
  task, so measure.
- **Android release:** works on one phone (Pixel 8, Android 17, 2026-12-27): pairing with sound, music, player
  buttons, reconnecting and a firmware update. Older Android versions and other makers are untested, and the release
  build here is signed with the debug key unless a release key is set up.
- **OTA hardening:** test power cuts and a second phone; consider signed images.
- **Mac/PC tool parity:** a desktop UI over the same protocol.
