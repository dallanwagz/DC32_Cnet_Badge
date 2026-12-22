# Fony Bitman phone app

Flutter app for iPhone (iOS 15+) and Android (7+). It controls the badge over Bluetooth Low Energy: lights, volume,
touch pads and firmware updates.

- **Look:** `../../Docs/app-design/DESIGN.md`; every screen is in `../../Docs/app-design/screenshots/`.
- **Behaviour:** `../led_fx_tests/SPEC-APP.md`. Change the numbered rules first, then the code.
- **Bluetooth protocol:** `../led_fx_tests/SPEC-BLE.md`, `SPEC-IDLE.md`, `SPEC-OTA.md` and `SPEC-PLAYER.md`.
- **Code map, signing and known pitfalls:** `../../HANDOFF.md`, sections 7 and 9.

## Build and test

```sh
flutter pub get
flutter analyze
flutter test                                    # about 30 s, no badge or phone needed
flutter build apk --release && ./tool/check_android_release.sh
flutter build ios --release --no-codesign
```

Install on an iPhone from the Mac, but open the app by hand (HANDOFF.md, gotcha 2).

The tests run the whole app against `FakeBadgeLink` (a badge in memory) and `FakePhone` (Bluetooth permission). To
render every screen: `SCREENSHOTS=<dir> flutter test test/screenshots_test.dart`.

## Icon and launch screen

`./tool/make_icons.py` (needs `uv`) draws the icon, the badge as a boombox, for iOS and Android. Change the picture
there, not the PNG or XML files. There are three drawings: `detailed()`, `simple()` for sizes below 64 px, and the one-colour
`silhouette()` for Android's themed icons. `./tool/make_icons.py --preview FILE.png` shows them at real sizes, under
Android's masks and against its safe zone; `Docs/app-design/06-icon.png` is the current result. The launch
screen is plain black: `ios/Runner/Base.lproj/LaunchScreen.storyboard` and
`android/app/src/main/res/values*/styles.xml`.

## Release

1. Bundle the badge firmware: `../tools/bundle_firmware.sh`. Without it the app builds but cannot offer updates.
2. Raise `version` in `pubspec.yaml`; the number after `+` must go up for every upload.
3. Run the tests above.
4. **Android:** put the upload key in `android/key.properties` (never in git):

   ```
   storeFile=/path/to/upload.jks
   storePassword=...
   keyAlias=upload
   keyPassword=...
   ```

   Then `flutter build appbundle --release`. Without that file the build is signed with the debug key, which Play
   refuses. `check_android_release.sh` prints which key signed an APK.
5. **iOS:** `flutter build ipa --release` with an Apple Distribution certificate for team `TLYZS5M3LM`. The project
   sets no team, so choose it in Xcode or pass `DEVELOPMENT_TEAM`.
6. In both stores the app collects no data. Tell the reviewers that it needs the badge, and give them a video.
