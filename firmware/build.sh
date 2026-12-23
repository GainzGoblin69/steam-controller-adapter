#!/usr/bin/env bash
# Builds firmware.bin / firmware.uf2 for the Adafruit Feather RP2040 USB Host (#5723).
# Needs: git, make, cmake, python3 and gcc-arm-none-eabi with newlib.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
work="${1:-$here/build}"
upstream=https://github.com/joypad-ai/joypad-os.git
commit=e9e5c87aec2fcd318524013426d11a3a757ec3e4
if [ ! -d "$work/.git" ]; then
  git clone "$upstream" "$work"
  git -C "$work" checkout -q "$commit"
  git -C "$work" submodule update --init --depth 1
  git -C "$work/src/lib/pico-sdk" submodule update --init --depth 1 lib/btstack lib/mbedtls
  "$work/patches/apply.sh"
  git -C "$work" apply "$here/joypad-os.patch"
fi
cp -r "$here/src" "$here/tests" "$work/"
"$work/tests/sc2_switch/run.sh"
make -C "$work" usb2usb_feather_rp2040_usb_host
cp "$work/src/build/joypad_usb_feather_rp2040_usb_host.bin" "$here/firmware.bin"
cp "$work/src/build/joypad_usb_feather_rp2040_usb_host.uf2" "$here/firmware.uf2"
echo "Built $here/firmware.bin. To publish: python3 tools/release.py firmware/firmware.bin"
