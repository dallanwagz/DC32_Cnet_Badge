#!/bin/bash
# Compiles the band analysis with the badge's own compiler and flags, runs the result in an instruction simulator and
# prints its cost (SPEC.md Y13). Fails if the ESP32 code and the host code disagree. Needs the toolchain of HANDOFF.md
# in ~/.arduino-badge (or $ARDUINO_BADGE), python3 and clang++.
set -e
cd "$(dirname "$0")"
S=../DC32_Cnet_Badge
B=${ARDUINO_BADGE:-$HOME/.arduino-badge}
X=$(ls "$B"/data/packages/esp32/tools/xtensa-esp32-elf-gcc/*/bin/xtensa-esp32-elf-g++ | head -1)
O=$(mktemp -d)
trap 'rm -rf "$O"' EXIT
cat > "$O/ld" <<'L'
SECTIONS {
  . = 0x3F400000; .rodata : { *(.rodata .rodata.*) }
  . = 0x3FFB0000; .data : { *(.data .data.*) } .bss : { *(.bss .bss.* COMMON) }
  . = 0x400D0000; .lits : { *(.literal .literal.*) } .text : { *(.text .text.*) }
  /DISCARD/ : { *(.xt.* .comment .eh_frame* .gcc_except_table* .xtensa.info .debug*) }
}
L
# The flags of core 2.0.12's platform.txt that change the code
"$X" -mlongcalls -ffunction-sections -fdata-sections -freorder-blocks -fstack-protector -fstrict-volatile-bitfields \
  -fno-jump-tables -fno-tree-switch-conversion -std=gnu++11 -fexceptions -fno-rtti -w -Os -I$S -nostartfiles \
  -Wl,-T,"$O/ld" -Wl,-e,main esp32_cost.cpp $S/audio_bands.cpp -o "$O/esp32.elf"
clang++ -std=c++11 -O1 -I$S esp32_cost.cpp $S/audio_bands.cpp -o "$O/host"
python3 xtensa_cost.py "${X%g++}objdump" "$O/esp32.elf" prepare levelLoop push4096 'analyseBlock*4' push4096 \
  'analyseBlock*4' | tee "$O/out"
esp=$(awk 'NR > 1 { printf "%s%s", (NR > 2 ? " " : ""), $2 }' "$O/out")
host=$("$O/host")
[ "$esp" = "$host" ] || { echo "ESP32 and host results differ: $esp / $host"; exit 1; }
echo "ESP32 and host results are the same"
