#!/usr/bin/env bash
# Build a firmware release for over-the-air updates (SPEC-OTA F2/G11, V1).
#
#   Software/tools/bundle_firmware.sh            next build number (FW_BUILD + 1)
#   Software/tools/bundle_firmware.sh 7          this build number (must be higher than the current one)
#
# Writes Software/DC32_Cnet_Badge/fw_version.h, compiles with the pinned toolchain (esp32 core 2.0.12,
# partition scheme min_spiffs) and puts the image and its manifest where the app bundles them:
#   Software/badge_app/assets/firmware/badge.bin
#   Software/badge_app/assets/firmware/badge.json   {"build", "version", "size", "sha256"}
# The same pair works with `badgectl.py ota Software/badge_app/assets/firmware/badge.bin`.
set -euo pipefail
SW="$(cd "$(dirname "$0")/.." && pwd)"
SKETCH="$SW/DC32_Cnet_Badge"
OUT="$SW/badge_app/assets/firmware"
ACLI="${ACLI:-$HOME/.arduino-badge/acli}"       # arduino-cli with the pinned toolchain
BUILD_DIR="${BUILD_DIR:-$HOME/.arduino-badge/build-release}"

current=$(sed -n 's/^#define FW_BUILD \([0-9]*\).*/\1/p' "$SKETCH/fw_version.h")
build="${1:-$((current + 1))}"
[[ "$build" =~ ^[0-9]+$ ]] || { echo "build number must be a whole number" >&2; exit 2; }
(( build > current )) || { echo "build $build is not higher than the current $current" >&2; exit 2; }

sha=$(git -C "$SW" rev-parse --short HEAD)
dirty=""
git -C "$SW" diff --quiet HEAD -- . ':!DC32_Cnet_Badge/fw_version.h' ':!badge_app/assets/firmware' || dirty="-dirty"
version="$build-$sha$dirty"
cat > "$SKETCH/fw_version.h" <<EOF
#pragma once
// Firmware version (SPEC-OTA F2/G11). Software/tools/bundle_firmware.sh rewrites this for each release;
// FW_BUILD is the release number and only ever goes up.
#define FW_BUILD $build
#define FW_VERSION "$version"
EOF

"$ACLI" compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --build-path "$BUILD_DIR" "$SKETCH" \
  | grep -E "Sketch uses|error" || true
bin="$BUILD_DIR/DC32_Cnet_Badge.ino.bin"
[[ -f "$bin" ]] || { echo "no firmware image at $bin" >&2; exit 1; }
size=$(stat -f %z "$bin" 2>/dev/null || stat -c %s "$bin")
(( size <= 0x1E0000 )) || { echo "image is $size bytes, more than the 0x1E0000 slot" >&2; exit 1; }
mkdir -p "$OUT"
cp "$bin" "$OUT/badge.bin"
digest=$(shasum -a 256 "$OUT/badge.bin" | cut -d' ' -f1)
printf '{"build": %d, "version": "%s", "size": %d, "sha256": "%s"}\n' "$build" "$version" "$size" "$digest" \
  > "$OUT/badge.json"
echo "firmware $version: $size bytes, sha256 $digest"
echo "  $OUT/badge.bin"
echo "  $OUT/badge.json"
