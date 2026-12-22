# DC32_Cnet_Badge - Software
 Developed in Microchip Studio with Visual Micro, but can be edited & uploaded with Arduino IDE.

## Lights without music

With no music playing (or no phone connected for audio) the LEDs run an idle animation: rainbow, theater
chase, colour wipe, scanner, twinkle, fire, breathe or comets, or all of them in turn (the default, two
minutes each). Hold Fwd or Rwd for about a second to step through them; while music plays the same hold
changes the music mode. Speed, minutes per animation and brightness are settings (app or `badgectl`).
Connecting or disconnecting audio shows a one-second cyan or blue flash. Spec: `led_fx_tests/SPEC-IDLE.md`.

## Updating the firmware from the phone (OTA)

The app carries the matching badge firmware and installs it over Bluetooth: Settings tab, Badge firmware,
Update badge firmware (stop music first; about 2 minutes). The badge writes the new image to its spare slot,
checks it (SHA-256, ESP-IDF image check, read-back), restarts into it, and keeps it only after the app
reconnects and confirms; otherwise it returns to the previous firmware within 10 minutes. From a Mac:
`./badgectl.py ota ../badge_app/assets/firmware/badge.bin`. Spec: `led_fx_tests/SPEC-OTA.md`.

To make a release: `tools/bundle_firmware.sh` (bumps FW_BUILD in `fw_version.h`, builds with the pinned
toolchain and the `min_spiffs` partition scheme, and writes `badge_app/assets/firmware/badge.bin` and
`badge.json`), then build the app. The partition scheme has two 1.9 MB app slots; a badge still on the old
layout needs one USB flash with `PartitionScheme=min_spiffs` first (settings and pairings are kept).

## Changing settings over Bluetooth

The firmware offers a BLE service for the LED mode, brightness, animation speeds, volume step and
touch-pad thresholds. Settings are saved on the badge and survive a power cycle. The protocol is in
`led_fx_tests/SPEC-BLE.md`, amended to version 2 by `SPEC-IDLE.md`.

- **Pairing:** hold Play for 3 seconds (the lights pulse blue) and pair within 60 seconds; the lights
  flash green when it works. Only a paired device can read or change settings.
- **From a phone:** the Flutter app in `badge_app/`.
- **From a Mac or PC:** `tools/badgectl.py` (needs [uv](https://docs.astral.sh/uv/)), for example
  `./badgectl.py mode rainbow`, `./badgectl.py idle twinkle` or `./badgectl.py set brightness=96`. Run
  `./badgectl.py -h` for help.

## Tests

The LED renderer (`led_fx.*`) and the settings code (`badge_settings.*`) are plain C++ and build on a
desktop. From `led_fx_tests/`:

    clang++ -std=c++11 -I../DC32_Cnet_Badge test_t1.cpp ../DC32_Cnet_Badge/led_fx.cpp -o t && ./t

Do the same for `test_t2`, `test_c` and `acceptance_test`. For `test_s`, `acceptance_ble_test` and
`acceptance_idle_test`, link both
`../DC32_Cnet_Badge/badge_settings.cpp` and `../DC32_Cnet_Badge/led_fx.cpp`. The `acceptance_*` files test
the rules in `SPEC.md` and `SPEC-BLE.md` and were written separately from the code.
`acceptance_ota_test` builds with `../DC32_Cnet_Badge/badge_ota.cpp` alone.
