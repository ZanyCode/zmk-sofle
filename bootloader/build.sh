#!/usr/bin/env bash
# Builds the zmk-sofle bootloader: Adafruit_nRF52_Bootloader 0.11.0 for the nice!nano with
# bootloader/sofle-ble-dfu-recovery.patch, in the ZMK build container (scripts/build-bootloader.ps1).
# Output in /repo/firmware/bootloader/: the self-update .uf2 (copy onto the NICENANO drive) and
# the plain .hex (for an SWD programmer).
set -euo pipefail

UPSTREAM=https://github.com/adafruit/Adafruit_nRF52_Bootloader.git
TAG=0.11.0
COMMIT=c67f0bcf0fa8e841426335b1bbde91cda6ca1f50
# Shown by the bootloader (INFO_UF2.TXT, Bluetooth Device Information): bump it with the patch.
VERSION=0.11.0-sofle7
BOARD=nice_nano

SRC=/tmp/bootloader-src
OUT=/repo/firmware/bootloader

rm -rf "$SRC"
git clone --quiet --depth 1 --branch "$TAG" "$UPSTREAM" "$SRC"
cd "$SRC"
if [ "$(git rev-parse HEAD)" != "$COMMIT" ]; then
    echo "Tag $TAG is $(git rev-parse HEAD), expected $COMMIT" >&2
    exit 1
fi
# The submodules the nRF52840 build needs (tinycrypt only for signed builds).
git submodule update --init --depth 1 lib/tinyusb lib/nrfx lib/uf2
git apply --verbose /repo/bootloader/sofle-ble-dfu-recovery.patch

python3 -c "import intelhex" 2>/dev/null || pip3 install --quiet intelhex

# The compiler upstream builds its releases with (.github/workflows/githubci.yml). The Zephyr
# SDK's GCC 12.2 in this image built a bootloader whose Bluetooth link died on the first image
# packets whenever the link ran on the 1M PHY (bootloader/README.md). Downloaded once into the
# /toolchain volume, checked against Arm's published SHA-256.
TC_NAME=arm-gnu-toolchain-12.3.rel1-x86_64-arm-none-eabi
TC_URL=https://developer.arm.com/-/media/Files/downloads/gnu/12.3.rel1/binrel/$TC_NAME.tar.xz
TC_SHA256=12a2815644318ebcceaf84beabb665d0924b6e79e21048452c5331a56332b309
if [ ! -x "/toolchain/$TC_NAME/bin/arm-none-eabi-gcc" ]; then
    echo "Downloading $TC_NAME ..."
    python3 - "$TC_URL" "$TC_SHA256" <<'EOF'
import hashlib, sys, tarfile, urllib.request
url, expected = sys.argv[1], sys.argv[2]
path = "/toolchain/download.tar.xz"
urllib.request.urlretrieve(url, path)
actual = hashlib.sha256(open(path, "rb").read()).hexdigest()
if actual != expected:
    sys.exit("SHA-256 mismatch: " + actual)
tarfile.open(path).extractall("/toolchain")
EOF
    rm -f /toolchain/download.tar.xz
fi

BUILD=_build/build-$BOARD
NAME=${BOARD}_bootloader-$VERSION
make -j"$(nproc)" BOARD=$BOARD GIT_VERSION=$VERSION PYTHON=python3 \
     CROSS_COMPILE="/toolchain/$TC_NAME/bin/arm-none-eabi-" \
     "$BUILD/update-${NAME}_nosd.uf2" "$BUILD/${NAME}_nosd.hex"

mkdir -p "$OUT"
cp "$BUILD/update-${NAME}_nosd.uf2" "$BUILD/${NAME}_nosd.hex" "$OUT/"
ls -l "$OUT"
