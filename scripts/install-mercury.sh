#!/usr/bin/env bash
# Build and install the Mercury HF modem (Rhizomatica) from source.
# Mercury speaks the VARA TCP protocol, so Pat reaches it with varahf://.
#   usage: install-mercury.sh [--force]
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

force=0; [[ "${1:-}" == "--force" ]] && force=1
if command -v mercury >/dev/null && [[ $force -eq 0 ]]; then
  if mercury -V 2>&1 | grep -q "${MERCURY_REF#v}"; then
    say "Mercury $MERCURY_REF already installed"
    exit 0
  fi
fi

# hamlib: CAT PTT; hidapi: CM108 PTT; gpiod: Pi GPIO PTT; ssl/sodium: crypto.
apt_install build-essential git ca-certificates pkg-config alsa-utils \
  libasound2-dev libpulse-dev libhamlib-dev libhidapi-dev libgpiod-dev \
  libssl-dev libsodium-dev

warn_low_memory
src=$(git_checkout "$MERCURY_REPO" "$MERCURY_REF" mercury)
jobs=$(make_jobs)
say "Building Mercury $MERCURY_REF (make -j$jobs). This is slow on a CM0; be patient."
make -C "$src" -j"$jobs" || build_failed "Mercury $MERCURY_REF"
make -C "$src" install prefix="$ZL_PREFIX"

add_user_to_groups "$(target_user)" audio dialout plugdev gpio
say "Installed: $("$ZL_PREFIX/bin/mercury" -V 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -v -i 'configuration file' | head -1)"
