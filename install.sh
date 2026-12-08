#!/usr/bin/env bash
# Build and install ZeroLink on the CardputerZero (Debian 13 "trixie"),
# or any Debian/Raspberry Pi OS machine (uConsole, desktop, ...).
#
#   sudo ./install.sh              build, then install to /usr/local
#   sudo ./install.sh --all        also install Pat + all modems (= Setup > Install everything)
#   sudo ./install.sh --uninstall  remove ZeroLink (Pat, modems and settings stay)
#   PREFIX=/usr sudo -E ./install.sh
#
# ZeroLink is C (ncursesw + cJSON). Building needs a compiler and two -dev
# packages; it takes well under a minute on the CM0.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
prefix="${PREFIX:-/usr/local}"

if [[ $EUID -ne 0 ]]; then
  exec sudo PREFIX="$prefix" bash "$0" "$@"
fi

mode=install; with_all=0
for a in "$@"; do
  case "$a" in
    --all) with_all=1 ;;
    --uninstall) mode=uninstall ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) echo "unknown option $a" >&2; exit 2 ;;
  esac
done

if [[ $mode == uninstall ]]; then
  make -C "$here" PREFIX="$prefix" uninstall
  echo "ZeroLink removed. Pat, the modems and your settings (~/.config/zerolink) were left in place."
  exit 0
fi

export DEBIAN_FRONTEND=noninteractive
need=()
for pkg in build-essential pkg-config libncurses-dev libcjson-dev alsa-utils; do
  dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q "install ok installed" || need+=("$pkg")
done
if [[ ${#need[@]} -gt 0 ]]; then
  echo "==> Installing build dependencies: ${need[*]}"
  apt-get update -q
  apt-get install -y -q --no-install-recommends "${need[@]}"
fi

# Build as the user who ran sudo, so build/ in the checkout is not root's.
echo "==> Building"
if [[ -n "${SUDO_USER:-}" && "$SUDO_USER" != root ]]; then
  sudo -u "$SUDO_USER" make -C "$here" -j"$(nproc)"
else
  make -C "$here" -j"$(nproc)"
fi

echo "==> Installing to $prefix"
make -C "$here" PREFIX="$prefix" install

if [[ $with_all -eq 1 ]]; then
  bash "$prefix/share/zerolink/scripts/install-all.sh"
fi

echo
echo "Run 'zerolink' to start (or 'zerolink --demo' to look around first)."
