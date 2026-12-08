#!/usr/bin/env bash
# The CardputerZero store screenshots (320x170 PNGs, listed in
# app-builder.json): ZeroLink's demo mode on a file framebuffer, one screen
# per run. Needs a build (make) and python3-pil.
#   usage: tools/store-screenshots.sh [OUTDIR]   (default packaging/store/screenshots)
set -euo pipefail
cd "$(dirname "$0")/.."
out="${1:-packaging/store/screenshots}"
[[ -x build/zerolink ]] || make
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export HOME="$tmp/home" XDG_CONFIG_HOME="$tmp/home/.config" XDG_STATE_HOME="$tmp/home/.state" \
  XDG_DATA_HOME="$tmp/home/.data" FBSHOT_SCALE=1
mkdir -p "$out" "$HOME"
shot() { # name, keys
  python3 tools/fbshot.py "$tmp/$1" 320x170 "wait:1.5 $2 wait:1 shot:$1" >/dev/null
  cp "$tmp/$1/$1.png" "$out/$1.png"
  echo "$out/$1.png"
}
shot 01-home ""
shot 02-inbox "ENTER wait:1"
shot 03-message "ENTER wait:1 ENTER wait:1"
shot 04-connect "DOWN DOWN DOWN ENTER wait:1"
shot 05-modems "DOWN DOWN DOWN DOWN ENTER wait:1"
shot 06-setup "DOWN DOWN DOWN DOWN DOWN DOWN DOWN ENTER wait:1.5"
