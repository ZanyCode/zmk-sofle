#!/usr/bin/env bash
# Builds the build.yaml targets inside the zmkfirmware/zmk-build-arm container.
# Locally: started by scripts/build.ps1. On GitHub: by .github/workflows/build.yml.
#
# REPO     this repository (keyboard config, board, and ZMK in zmk/)
# WS       west workspace with Zephyr and its modules, plus build dirs
# ZMK_SRC  the ZMK sources (zmk/ of this repo; build.ps1 mounts it at $WS/zmk)
set -euo pipefail

REPO=${REPO:-/repo}
WS=${WS:-/ws}
ZMK_SRC=${ZMK_SRC:-$WS/zmk}
TARGET=${TARGET:-}
PRISTINE=${PRISTINE:-0}
FORCE_UPDATE=${FORCE_UPDATE:-0}

git config --global --add safe.directory '*'
mkdir -p "$WS/config" "$REPO/firmware"
cd "$WS"

# The workspace manifest is zmk/app/west.yml without its "self" section: it lists Zephyr and
# the modules (pinned in that file), while ZMK itself comes from this repository.
wanted_manifest=$(python3 - "$ZMK_SRC/app/west.yml" <<'PY'
import sys, yaml
manifest = yaml.safe_load(open(sys.argv[1]))
manifest["manifest"].pop("self", None)
print(yaml.safe_dump(manifest, sort_keys=False), end="")
PY
)

if [ ! -d .west ] || [ "$FORCE_UPDATE" = 1 ] || [ "$wanted_manifest" != "$(cat config/west.yml 2>/dev/null)" ]; then
  printf '%s\n' "$wanted_manifest" > config/west.yml
  [ -d .west ] || west init -l config
  echo "=== west update"
  west update --fetch-opt=--filter=tree:0
fi
# Registers Zephyr in ~/.cmake, which lives in the container and is gone on the next run.
# Without it, only build dirs configured in the same run as "west update" would work.
west zephyr-export > /dev/null

# One line per build.yaml entry: artifact|board|shield|snippet|cmake-args.
# "|" rather than a tab: read merges consecutive whitespace separators, losing empty fields.
# Artifact names follow the old GitHub Actions build.
python3 - "$REPO/build.yaml" > /tmp/targets <<'PY'
import sys, yaml
for entry in yaml.safe_load(open(sys.argv[1]))["include"]:
    board = entry["board"]
    shield = entry.get("shield", "")
    name = entry.get("artifact-name") or "-".join(
        part for part in (shield.replace(" ", "-"), board.replace("/", "_"), "zmk") if part)
    print("|".join((name, board, shield, entry.get("snippet", ""), entry.get("cmake-args", ""))))
PY

# Bluetooth update package for the Adafruit nRF52 bootloader (legacy Nordic DFU, as made by
# "adafruit-nrfutil dfu genpkg --dev-type 0x0052"): the app image plus a 14-byte init packet
# (device type, revision, app version, required SoftDevice list = any, CRC16 of the image).
# Uploaded by scripts/flash-ble.ps1 or the nRF Device Firmware Update app.
make_dfu_package() {
  python3 - "$1" "$2" <<'PY'
import binascii, json, struct, sys, zipfile
image = open(sys.argv[1], "rb").read()
crc = binascii.crc_hqx(image, 0xFFFF)  # CRC-16/CCITT-FALSE, as Nordic's crc16_compute
fields = {"device_type": 0x0052, "device_revision": 0xFFFF,
          "application_version": 0xFFFFFFFF, "softdevice_req": [0xFFFE], "firmware_crc16": crc}
init = struct.pack("<HHIHHH", fields["device_type"], fields["device_revision"],
                   fields["application_version"], 1, 0xFFFE, crc)
manifest = {"manifest": {"application": {"bin_file": "application.bin",
                                         "dat_file": "application.dat",
                                         "init_packet_data": fields},
                         "dfu_version": 0.5}}
with zipfile.ZipFile(sys.argv[2], "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("manifest.json", json.dumps(manifest, indent=4))
    z.writestr("application.bin", image)
    z.writestr("application.dat", init)
PY
}

# Commit of this repository, compiled into the firmware (read by the management app).
commit=$(git -C "$REPO" rev-parse --short=12 HEAD 2>/dev/null || echo unknown)
if [ -n "$(git -C "$REPO" status --porcelain 2>/dev/null)" ]; then
  commit="$commit-dirty"
fi
echo "=== firmware commit $commit"

built=0
while IFS='|' read -r name board shield snippet cmake_args; do
  if [ -n "$TARGET" ] && [[ "$name" != *"$TARGET"* ]]; then
    continue
  fi
  dir="$WS/build/$name"
  if [ "$PRISTINE" = 1 ]; then
    rm -rf "$dir"
  fi
  echo "=== building $name"
  # shellcheck disable=SC2086 # cmake_args is a space-separated list on purpose
  west build -s "$ZMK_SRC/app" -d "$dir" -b "$board" ${snippet:+-S "$snippet"} -- \
    -DZMK_CONFIG="$REPO/config" -DZMK_EXTRA_MODULES="$REPO" ${shield:+-DSHIELD="$shield"} \
    -DZMK_FIRMWARE_COMMIT="$commit" \
    $cmake_args < /dev/null
  cp "$dir/zephyr/zmk.uf2" "$REPO/firmware/$name.uf2"
  make_dfu_package "$dir/zephyr/zmk.bin" "$REPO/firmware/$name.zip"
  built=$((built + 1))
done < /tmp/targets

if [ "$built" = 0 ]; then
  echo "No build.yaml entry matches '$TARGET'." >&2
  exit 1
fi
echo "=== done: $built firmware file(s) in firmware/"
