#!/bin/sh
# Checks a built release APK: permissions, name, BLE library after R8, and which key signed it (SPEC-APP SR7, SR15).
#   flutter build apk --release && ./tool/check_android_release.sh
cd "$(dirname "$0")/.." || exit 1
apk=${1:-build/app/outputs/flutter-apk/app-release.apk}
tools=$(ls -d "${ANDROID_HOME:?}"/build-tools/* | sort -V | tail -1)
bad=0
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: got '$2', want '$3'"; bad=1; fi; }

badging=$("$tools/aapt2" dump badging "$apk") || exit 1
manifest=$("$tools/aapt2" dump xmltree --file AndroidManifest.xml "$apk")
permissions=$(echo "$badging" | grep '^uses-permission')
check "name" "$(echo "$badging" | sed -n "s/^application-label:'\(.*\)'/\1/p")" "Fony Bitman"
check "application id" "$(echo "$badging" | sed -n "s/^package: name='\([^']*\)'.*/\1/p")" "com.dallanwagz.fony_bitman"
check "location only up to Android 11" "$(echo "$permissions" | grep LOCATION)" \
  "uses-permission: name='android.permission.ACCESS_FINE_LOCATION' maxSdkVersion='30'"
check "no uses-permission-sdk-23 left" "$(echo "$manifest" | grep -c 'uses-permission-sdk-23')" 0
check "scanning never for location" "$(echo "$badging" | grep "BLUETOOTH_SCAN" | grep -c neverForLocation)" 1
check "connect permission" "$(echo "$permissions" | grep -c BLUETOOTH_CONNECT)" 1
check "location hardware not required" "$(echo "$badging" | grep "^  uses-feature: name='android.hardware.location" | wc -l | tr -d ' ')" 0
dex=$(mktemp -d); unzip -qo "$apk" 'classes*.dex' -d "$dex"
check "BLE messages kept by R8" \
  "$(cat "$dex"/*.dex | strings | grep -c 'Lcom/signify/hue/flutterreactiveble/ProtobufModel$BleStatusInfo;')" 1
rm -r "$dex"
# apksigner needs Java; use the one Flutter uses when none is on the path.
java -version > /dev/null 2>&1 || {
  JAVA_HOME=$(flutter config --list 2> /dev/null | sed -n 's/^ *jdk-dir: \(\/[^ ]*\).*/\1/p')
  export JAVA_HOME
}
signer=$("$tools/apksigner" verify --print-certs "$apk" 2>&1 | sed -n 's/^.*certificate DN: //p' | head -1)
echo "signed by: ${signer:-unknown (apksigner failed)}"
[ -n "$signer" ] || bad=1
exit $bad
