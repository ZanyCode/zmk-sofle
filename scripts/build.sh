#!/usr/bin/env bash
# Runs inside the zmkfirmware/zmk-build-arm container. Start it with scripts/build.ps1.
#
# /ws    Docker volume with the west workspace (zmk, zephyr, modules) and build dirs
# /repo  this repository
# /zmk-src (optional) a local ZMK checkout to build against instead of the one in west.yml
set -euo pipefail

WS=/ws
REPO=/repo
TARGET=${TARGET:-}
PRISTINE=${PRISTINE:-0}
FORCE_UPDATE=${FORCE_UPDATE:-0}

git config --global --add safe.directory '*'
mkdir -p "$WS/config" "$REPO/firmware"
cd "$WS"

# The workspace manifest is a copy of config/west.yml, optionally pointing zmk at /zmk-src.
wanted_manifest=$(python3 - "$REPO/config/west.yml" <<'PY'
import os, subprocess, sys, yaml
manifest = yaml.safe_load(open(sys.argv[1]))
if os.path.isdir("/zmk-src"):
    branch = subprocess.check_output(
        ["git", "-C", "/zmk-src", "rev-parse", "--abbrev-ref", "HEAD"], text=True).strip()
    for project in manifest["manifest"]["projects"]:
        if project["name"] == "zmk":
            project.pop("remote", None)
            project["url"] = "/zmk-src"
            project["revision"] = branch
print(yaml.safe_dump(manifest, sort_keys=False), end="")
PY
)

if [ -d /zmk-src ]; then
  FORCE_UPDATE=1 # pick up new commits in the local checkout
fi

if [ ! -d .west ] || [ "$FORCE_UPDATE" = 1 ] || [ "$wanted_manifest" != "$(cat config/west.yml 2>/dev/null)" ]; then
  printf '%s\n' "$wanted_manifest" > config/west.yml
  [ -d .west ] || west init -l config
  echo "=== west update"
  west update --fetch-opt=--filter=tree:0
  west zephyr-export
fi

# One line per build.yaml entry: artifact, board, shield, snippet, cmake-args.
# Artifact names follow the GitHub Actions build.
python3 - "$REPO/build.yaml" > /tmp/targets <<'PY'
import sys, yaml
for entry in yaml.safe_load(open(sys.argv[1]))["include"]:
    board = entry["board"]
    shield = entry.get("shield", "")
    name = entry.get("artifact-name") or "-".join(
        part for part in (shield.replace(" ", "-"), board.replace("/", "_"), "zmk") if part)
    # "|" rather than a tab: read merges consecutive whitespace separators, losing empty fields.
    print("|".join((name, board, shield, entry.get("snippet", ""), entry.get("cmake-args", ""))))
PY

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
  west build -s zmk/app -d "$dir" -b "$board" ${snippet:+-S "$snippet"} -- \
    -DZMK_CONFIG="$REPO/config" -DZMK_EXTRA_MODULES="$REPO" ${shield:+-DSHIELD="$shield"} \
    $cmake_args < /dev/null
  cp "$dir/zephyr/zmk.uf2" "$REPO/firmware/$name.uf2"
  built=$((built + 1))
done < /tmp/targets

if [ "$built" = 0 ]; then
  echo "No build.yaml entry matches '$TARGET'." >&2
  exit 1
fi
echo "=== done: $built firmware file(s) in firmware/"
