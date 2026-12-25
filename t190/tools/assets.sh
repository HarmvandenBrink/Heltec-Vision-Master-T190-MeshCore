#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2026 Harm van den Brink
# Makes the fonts and emoji of the T190 screen again (t190_fonts.h and t190_emoji.h), in an Apple container.
# Only needed after a change in make_assets.py. Set T190_CACHE to a folder to keep the downloads (about 45 MB).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
if [ -n "${T190_CACHE:-}" ]; then
  cache=$T190_CACHE
  mkdir -p "$cache"
else
  cache=$(mktemp -d)
  trap 'rm -rf "$cache"' EXIT
fi
container run --rm --dns 1.1.1.1 \
  -v "$root/t190/tools":/tools:ro \
  -v "$cache":/cache \
  -v "$root/src/helpers/ui/companion-t190":/out \
  docker.io/library/python:3.12-slim sh -c '
    pip install -q --only-binary :all: --no-cache-dir --root-user-action=ignore --disable-pip-version-check \
      freetype-py==2.5.1 fonttools==4.58.0 pillow==11.2.1 numpy==2.2.6 uharfbuzz==0.56.4 &&
    python3 -I /tools/make_assets.py /cache /out'
