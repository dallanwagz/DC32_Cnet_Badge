# DC32_Cnet_Badge - Software
 Developed in Microchip Studio with Visual Micro, but can be edited & uploaded with Arduino IDE.

## Changing settings over Bluetooth

The firmware offers a BLE service for the LED mode, brightness, animation speeds, volume step and
touch-pad thresholds. Settings are saved on the badge and survive a power cycle. The protocol is in
`led_fx_tests/SPEC-BLE.md`.

- **Pairing:** hold Play for 3 seconds (the lights pulse blue) and pair within 60 seconds; the lights
  flash green when it works. Only a paired device can read or change settings.
- **From a phone:** the Flutter app in `badge_app/`.
- **From a Mac or PC:** `tools/badgectl.py` (needs [uv](https://docs.astral.sh/uv/)), for example
  `./badgectl.py mode rainbow` or `./badgectl.py set brightness=96`. Run `./badgectl.py -h` for help.

## Tests

The LED renderer (`led_fx.*`) and the settings code (`badge_settings.*`) are plain C++ and build on a
desktop. From `led_fx_tests/`:

    clang++ -std=c++11 -I../DC32_Cnet_Badge test_t1.cpp ../DC32_Cnet_Badge/led_fx.cpp -o t && ./t

Do the same for `test_t2`, `test_c` and `acceptance_test`. For `test_s` and `acceptance_ble_test`, link both
`../DC32_Cnet_Badge/badge_settings.cpp` and `../DC32_Cnet_Badge/led_fx.cpp`. The `acceptance_*` files test
the rules in `SPEC.md` and `SPEC-BLE.md` and were written separately from the code.
