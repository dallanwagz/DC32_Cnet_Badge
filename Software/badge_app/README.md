# Fony Bitman phone app

A Flutter app for iPhone and Android that changes the badge's settings over Bluetooth Low Energy: the LED
mode, brightness and animation speeds, the volume step, and the touch-pad thresholds (with live pad
readings for tuning them). It talks to the BLE service described in `../led_fx_tests/SPEC-BLE.md`.

## Pairing

Settings are readable and writable only by a paired phone. To pair, hold Play on the badge for 3 seconds
until the lights pulse blue, then connect from the app within 60 seconds; the lights flash green when the
phone is paired. Outside that window the badge refuses new pairings.

## Build and run

    flutter pub get
    flutter test
    flutter build apk --release      # Android: build/app/outputs/flutter-apk/app-release.apk
    flutter run                      # on a connected phone

Android needs compile SDK 37 (set in `android/app/build.gradle.kts`; `flutter_reactive_ble` requires it).
iOS needs Xcode and CocoaPods, and a signing team set in Xcode before it will run on a phone.

## Layout

- `lib/protocol.dart`: encodes and decodes the badge's byte formats (settings, status, pad readings).
- `lib/badge_link.dart`: the BLE connection (`ReactiveBleBadgeLink`) and an in-memory fake for tests.
- `lib/screens/`: the scan screen and the badge screen (status, settings and pads tabs).
- `test/acceptance_protocol_test.dart`: the spec's test vectors, written separately from the app code.
