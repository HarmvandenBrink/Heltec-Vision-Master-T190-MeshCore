#!/bin/bash
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2026 Harm van den Brink
# Build the colour screen firmware for the Heltec Vision Master T190.
#
#   t190/tools/build.sh            build, uses compiled files from the last run
#   t190/tools/build.sh --clean    build everything again
#
# Runs in Apple's "container", nothing is compiled or installed on the Mac.
# The project is copied into the container, so no .pio folder appears here. Without MeshCore in this folder, the
# right version of it is downloaded in the container first.
# Compilers and libraries stay in the volume "meshcoret190-pio" (delete it to start over:
# container volume delete meshcoret190-pio).
#
# Result in t190/bin/:
#   MeshCore-T190-color-merged.bin   everything, flash at address 0x0 (new install)
#   MeshCore-T190-color-app.bin      only the app, flash at address 0x10000 (update)
set -euo pipefail

ENV_NAME=Heltec_T190_color_ble
VOLUME=meshcoret190-pio
IMAGE=docker.io/library/python:3.12-bookworm
# The MeshCore version this code was made for (v1.19.0). Only fetched when this folder has no MeshCore in it.
MESHCORE_URL=https://github.com/meshcore-dev/MeshCore.git
MESHCORE_COMMIT=0ec908371c9e3e6c9244edff323990cfcf794a88
PIO_VERSION=6.1.19

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/t190/bin"
CLEAN=0

usage() { sed -n '4,17p' "$0" | sed 's/^# \{0,1\}//'; }
case "${1:-}" in
  "") ;;
  --clean) CLEAN=1 ;;
  -h|--help) usage; exit 0 ;;
  *) usage; exit 2 ;;
esac

if ! command -v container >/dev/null 2>&1; then
  echo "Apple's container tool is not installed." >&2
  exit 1
fi
if ! container system status >/dev/null 2>&1; then
  echo "The container system is not running. Start it with: container system start" >&2
  exit 1
fi

mkdir -p "$OUT"
if ! container volume inspect "$VOLUME" >/dev/null 2>&1; then
  container volume create "$VOLUME" >/dev/null
fi

# The quoted script runs inside the container.
if ! container run --rm --dns 1.1.1.1 --cpus 6 --memory 6G \
  -v "$ROOT":/src:ro -v "$OUT":/out -v "$VOLUME":/pio \
  -e ENV_NAME="$ENV_NAME" -e PIO_VERSION="$PIO_VERSION" -e CLEAN="$CLEAN" \
  -e MESHCORE_URL="$MESHCORE_URL" -e MESHCORE_COMMIT="$MESHCORE_COMMIT" \
  "$IMAGE" bash -c '
set -euo pipefail
export PLATFORMIO_CORE_DIR=/pio/core
export PLATFORMIO_WORKSPACE_DIR=/pio/workspace
export PLATFORMIO_SETTING_ENABLE_TELEMETRY=no
export PLATFORMIO_SETTING_CHECK_PLATFORMIO_INTERVAL=3650
export PIP_DISABLE_PIP_VERSION_CHECK=1 PIP_ROOT_USER_ACTION=ignore

# PlatformIO lives in the volume too, so later builds need no download
VENV=/pio/venv-$PIO_VERSION
if ! "$VENV/bin/pio" --version >/dev/null 2>&1; then
  echo "Installing PlatformIO $PIO_VERSION"
  rm -rf "$VENV"
  python -m venv "$VENV"
  "$VENV/bin/pip" install -q "platformio==$PIO_VERSION"
fi
export PATH="$VENV/bin:$PATH"

mkdir -p /work
if [ ! -f /src/platformio.ini ]; then
  echo "Downloading MeshCore $MESHCORE_COMMIT"
  git -C /work init -q
  git -C /work fetch -q --depth 1 "$MESHCORE_URL" "$MESHCORE_COMMIT"
  git -C /work -c advice.detachedHead=false checkout -q FETCH_HEAD
fi
tar -C /src --exclude=./.git --exclude=./.pio --exclude=./t190/bin --exclude=./t190/preview -cf - . | tar -C /work -xf -
cd /work

BUILD="$PLATFORMIO_WORKSPACE_DIR/build/$ENV_NAME"
if [ "$CLEAN" = 1 ]; then rm -rf "$BUILD"; fi
rm -f "$BUILD/firmware.bin" "$BUILD/firmware-merged.bin"

pio run -e "$ENV_NAME"
pio run -e "$ENV_NAME" -t mergebin

python -I - "$BUILD/firmware.bin" "$BUILD/firmware-merged.bin" <<"PY"
import sys
app = open(sys.argv[1], "rb").read()
merged = open(sys.argv[2], "rb").read()
def check(ok, what):
    print(("ok    " if ok else "WRONG ") + what)
    if not ok:
        sys.exit("The merged image is not what the T190 needs, nothing was copied.")
check(merged[0:1] == b"\xe9", "bootloader at 0x0")
check(merged[0x8000:0x8002] == b"\xaa\x50", "partition table at 0x8000")
check(merged[0x10000:0x10001] == b"\xe9", "app at 0x10000")
check(merged[0x10000:0x10000 + len(app)] == app, "app in merged image equals the app file")
print("app %d bytes, merged %d bytes" % (len(app), len(merged)))
PY

cp "$BUILD/firmware.bin" /out/MeshCore-T190-color-app.bin.new
cp "$BUILD/firmware-merged.bin" /out/MeshCore-T190-color-merged.bin.new
mv /out/MeshCore-T190-color-app.bin.new /out/MeshCore-T190-color-app.bin
mv /out/MeshCore-T190-color-merged.bin.new /out/MeshCore-T190-color-merged.bin
'; then
  echo "BUILD FAILED. Files in $OUT are from an earlier build, if there are any." >&2
  echo "(\"storage device attachment is invalid\" means that another build still uses the volume.)" >&2
  exit 1
fi

echo
ls -l "$OUT"/MeshCore-T190-color-*.bin
