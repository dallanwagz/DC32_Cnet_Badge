#!/bin/sh
# Builds and runs every host suite in parallel; prints each one's last line. Fails if any suite fails.
cd "$(dirname "$0")" || exit 1
S=../DC32_Cnet_Badge
O=$(mktemp -d)
trap 'rm -rf "$O"' EXIT
# test_bonds runs the real Bluetooth service: every header it asks for is fake_stack.h
mkdir -p "$O/inc/mbedtls"
for h in Arduino BLEDevice BLE2902 esp_attr esp_a2dp_api esp_gap_ble_api esp_gap_bt_api esp_gatts_api esp_idf_version mbedtls/aes; do
  echo '#include "fake_stack.h"' >"$O/inc/$h.h"
done
one() {
  X=
  F=$1
  case $1 in test_bonds*) X="-I$O/inc -I. $S/pair_service.cpp"; F=test_bonds ;; esac
  [ "$1" = test_bonds_447 ] && X="-DFAKE_IDF_PATCH=7 $X"  # K47, the test core
  clang++ -std=c++11 -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$S "$F.cpp" $S/led_fx.cpp \
    $S/audio_bands.cpp $S/badge_settings.cpp $S/badge_ota.cpp $S/badge_player.cpp $S/badge_pair.cpp $S/badge_pads.cpp $X -o "$O/$1" >"$O/$1.log" 2>&1 &&
    "$O/$1" >>"$O/$1.log" 2>&1
  echo $? >"$O/$1.rc"
}
T="test_t1 test_t2 test_c acceptance_test test_s acceptance_ble_test acceptance_idle_test acceptance_ota_test
  test_bands test_modes test_p test_v3 test_pair test_pads test_bonds test_bonds_447"
for t in $T; do one "$t" & done
wait
rc=0
for t in $T; do
  printf '%-22s %s\n' "$t" "$(tail -1 "$O/$t.log")"
  [ "$(cat "$O/$t.rc")" = 0 ] || { rc=1; grep -E "FAIL|error|warning" "$O/$t.log" | head -20; }
done
exit $rc
