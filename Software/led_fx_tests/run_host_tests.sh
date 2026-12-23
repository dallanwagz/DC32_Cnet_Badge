#!/bin/sh
# Builds and runs every host suite in parallel; prints each one's last line. Fails if any suite fails.
cd "$(dirname "$0")" || exit 1
S=../DC32_Cnet_Badge
O=$(mktemp -d)
trap 'rm -rf "$O"' EXIT
one() {
  clang++ -std=c++11 -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$S "$1.cpp" $S/led_fx.cpp \
    $S/audio_bands.cpp $S/badge_settings.cpp $S/badge_ota.cpp $S/badge_player.cpp $S/badge_pair.cpp $S/badge_pads.cpp -o "$O/$1" >"$O/$1.log" 2>&1 &&
    "$O/$1" >>"$O/$1.log" 2>&1
  echo $? >"$O/$1.rc"
}
T="test_t1 test_t2 test_c acceptance_test test_s acceptance_ble_test acceptance_idle_test acceptance_ota_test
  test_bands test_modes test_p test_v3 test_pair test_pads"
for t in $T; do one "$t" & done
wait
rc=0
for t in $T; do
  printf '%-22s %s\n' "$t" "$(tail -1 "$O/$t.log")"
  [ "$(cat "$O/$t.rc")" = 0 ] || { rc=1; grep -E "FAIL|error|warning" "$O/$t.log" | head -20; }
done
exit $rc
