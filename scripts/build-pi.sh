#!/usr/bin/env bash
# Builds the bare-metal kernel and collects everything the SD card needs in
# dist/sdcard/. Copy that folder's contents to a FAT32-formatted card.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$ROOT/pi-deps"
OUT="$ROOT/dist/sdcard"

if [[ ! -f "$DEPS/circle/Config.mk" ]]; then
    echo "Run scripts/setup-pi.sh first." >&2
    exit 1
fi

export PATH="$DEPS/toolchain/bin:$PATH"
make -C "$DEPS/circle/addon/SDCard" -j"$(getconf _NPROCESSORS_ONLN)"
make -C "$DEPS/circle/addon/fatfs" -j"$(getconf _NPROCESSORS_ONLN)"
if [[ ! -f "$DEPS/circle/addon/wlan/libwlan.a" ]]; then
    echo "Run scripts/setup-pi.sh again: it now also builds the WiFi libraries." >&2
    exit 1
fi
# Circle's settings changed since the last build: rebuild everything.
if ! cmp -s "$DEPS/circle/.drumbox-flags" "$ROOT/src/pi/.circle-flags"; then
    make -C "$ROOT/src/pi" clean >/dev/null
    cp "$DEPS/circle/.drumbox-flags" "$ROOT/src/pi/.circle-flags"
fi
make -C "$ROOT/src/pi" -j"$(getconf _NPROCESSORS_ONLN)"

# The image and its static data must end below Circle's KERNEL_MAX_SIZE,
# or the start-up stack overwrites them and the Pi hangs at power-up.
max=$(grep -o 'KERNEL_MAX_SIZE=0x[0-9A-Fa-f]*' "$DEPS/circle/Config.mk" | head -1 | cut -d= -f2)
max=$(( ${max:-0x200000} ))
end=$(( 0x$(aarch64-none-elf-nm "$ROOT/src/pi/kernel8.elf" | awk '$3 == "_end" {print $1}') ))
limit=$(( 0x80000 + max ))
echo "Kernel ends at $(printf 0x%X $end), limit $(printf 0x%X $limit) ($(( (limit - end) / 1024 )) KB to spare)."
if (( end > limit )); then
    echo "The kernel is too big for Circle's KERNEL_MAX_SIZE: raise --kernel-max-size in setup-pi.sh." >&2
    exit 1
fi

rm -rf "$OUT"
mkdir -p "$OUT"
cp "$DEPS/firmware/"{bootcode.bin,start.elf,fixup.dat,LICENCE.broadcom} "$OUT/"
cp "$ROOT/src/pi/config.txt" "$OUT/"
cp "$ROOT/src/pi/kernel8.img" "$OUT/"
# WiFi: the chip's firmware, and an example of the network file. Copy the
# example to wpa_supplicant.conf on the card and fill in your network.
mkdir -p "$OUT/firmware"
cp "$DEPS/wlan-firmware/"* "$OUT/firmware/"
cp "$ROOT/src/pi/wpa_supplicant.conf.example" "$OUT/"

echo
echo "SD card files in $OUT:"
ls -l "$OUT"
