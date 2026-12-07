#!/usr/bin/env bash
# One-time setup for the bare-metal Pi build: downloads the Arm GNU toolchain,
# the Circle library and the Raspberry Pi boot firmware into pi-deps/, then
# configures and builds Circle for a Raspberry Pi 3 (AArch64).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEPS="$ROOT/pi-deps"
CIRCLE_TAG="Step51.1.1"
TOOLCHAIN_VERSION="15.2.rel1"
# Circle's WLAN driver needs its hostap fork; the tag's tarball leaves the
# submodule empty. This is the commit Step51.1.1 points at.
HOSTAP_COMMIT="966cab4a3bc958e7ff304a46d91a6172a1bfecaf"
# WLAN firmware, the revision Circle's addon/wlan/firmware/Makefile pins.
WLAN_FIRMWARE="c9d3ae6584ab79d19a4f94ccf701e888f9f87a53"

mkdir -p "$DEPS"

case "$(uname -s)-$(uname -m)" in
    Darwin-arm64)  host="darwin-arm64" ;;
    Darwin-x86_64) host="darwin-x86_64" ;;
    Linux-x86_64)  host="x86_64" ;;
    Linux-aarch64) host="aarch64" ;;
    *) echo "unsupported host $(uname -s)-$(uname -m)" >&2; exit 1 ;;
esac

if [[ ! -x "$DEPS/toolchain/bin/aarch64-none-elf-gcc" ]]; then
    echo "Downloading Arm GNU toolchain $TOOLCHAIN_VERSION ($host)..."
    url="https://developer.arm.com/-/media/Files/downloads/gnu/$TOOLCHAIN_VERSION/binrel/arm-gnu-toolchain-$TOOLCHAIN_VERSION-$host-aarch64-none-elf.tar.xz"
    mkdir -p "$DEPS/toolchain"
    curl -fL "$url" | tar xJ -C "$DEPS/toolchain" --strip-components=1
fi
export PATH="$DEPS/toolchain/bin:$PATH"

if [[ ! -f "$DEPS/circle/Rules.mk" ]]; then
    echo "Downloading Circle $CIRCLE_TAG..."
    mkdir -p "$DEPS/circle"
    curl -fL "https://codeload.github.com/rsta2/circle/tar.gz/refs/tags/$CIRCLE_TAG" |
        tar xz -C "$DEPS/circle" --strip-components=1
fi

if [[ ! -f "$DEPS/circle/addon/wlan/hostap/wpa_supplicant/Makefile" ]]; then
    echo "Downloading hostap (WLAN supplicant)..."
    mkdir -p "$DEPS/circle/addon/wlan/hostap"
    curl -fL "https://codeload.github.com/rsta2/hostap/tar.gz/$HOSTAP_COMMIT" |
        tar xz -C "$DEPS/circle/addon/wlan/hostap" --strip-components=1
fi

echo "Building Circle libraries..."
cd "$DEPS/circle"
# Our fixes to Circle, each applied once (a reverse dry run succeeds once applied).
for p in "$ROOT"/scripts/patches/circle-*.patch; do
    if ! patch -p1 -R --dry-run -s -f < "$p" >/dev/null 2>&1; then
        echo "Applying $(basename "$p")..."
        patch -p1 -s -f < "$p"
    fi
done
# USE_USB_FIQ lets USB interrupts pre-empt the audio IRQ, which renders the synth.
# NO_BUSY_WAIT: a card or USB transfer started from a task lets the other
# tasks run while it waits. The recorder's writer task needs that, or a slow
# card would stall the main loop (and the clock it forwards).
# --kernel-max-size: the image plus its static data (.bss) must end below
# 0x80000 + this, or the start-up stack overwrites it and the Pi hangs at
# power-up. build-pi.sh checks it.
flags="-d USE_USB_FIQ -d NO_BUSY_WAIT --kernel-max-size 4"
if [[ "$(cat .drumbox-flags 2>/dev/null)" != "$flags" ]]; then
    ./configure -r 3 -p aarch64-none-elf- $flags -f
    ./makeall --nosample clean >/dev/null
    make -C addon/SDCard clean >/dev/null
    make -C addon/fatfs clean >/dev/null
    (cd addon/wlan && ./makeall --nosample clean >/dev/null)
    echo "$flags" > .drumbox-flags
fi
./makeall --nosample
make -C addon/SDCard
make -C addon/fatfs
(cd addon/wlan && ./makeall --nosample)

# WLAN chip firmware for the Pi 3 (43430) and 3B+ (43455): copied to SD:/firmware/.
mkdir -p "$DEPS/wlan-firmware"
base="https://github.com/RPi-Distro/firmware-nonfree/raw/$WLAN_FIRMWARE/debian/config/brcm80211"
for pair in brcmfmac43430-sdio.bin:cypress/cyfmac43430-sdio.bin \
            brcmfmac43430-sdio.txt:brcm/brcmfmac43430-sdio.txt \
            brcmfmac43430-sdio.clm_blob:cypress/cyfmac43430-sdio.clm_blob \
            brcmfmac43455-sdio.bin:cypress/cyfmac43455-sdio-minimal.bin \
            brcmfmac43455-sdio.txt:brcm/brcmfmac43455-sdio.txt \
            brcmfmac43455-sdio.clm_blob:cypress/cyfmac43455-sdio.clm_blob; do
    name="${pair%%:*}"
    if [[ ! -s "$DEPS/wlan-firmware/$name" ]]; then
        echo "Downloading WLAN firmware $name..."
        curl -fsSL -o "$DEPS/wlan-firmware/$name" "$base/${pair#*:}"
    fi
done

# Same firmware revision Circle's boot/Makefile pins.
firmware="$(sed -n 's/^FIRMWARE ?= //p' boot/Makefile)"
mkdir -p "$DEPS/firmware"
for f in bootcode.bin start.elf fixup.dat LICENCE.broadcom; do
    if [[ ! -s "$DEPS/firmware/$f" ]]; then
        echo "Downloading firmware $f..."
        curl -fsSL -o "$DEPS/firmware/$f" \
            "https://github.com/raspberrypi/firmware/raw/$firmware/boot/$f"
    fi
done

echo "Setup done. Build with scripts/build-pi.sh"
