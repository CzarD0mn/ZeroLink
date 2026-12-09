#!/usr/bin/env bash
# Build and install ardopcf (ARDOP soft modem) from source.
#   usage: install-ardop.sh [--force]
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

force=0; [[ "${1:-}" == "--force" ]] && force=1
if command -v ardopcf >/dev/null && [[ $force -eq 0 ]]; then
  if ardopcf -h 2>&1 | grep -q "Version $ARDOP_REF"; then
    say "ardopcf $ARDOP_REF already installed"
    exit 0
  fi
fi

apt_install build-essential git ca-certificates libasound2-dev alsa-utils

src=$(git_checkout "$ARDOP_REPO" "$ARDOP_REF" ardop)
say "Building ardopcf $ARDOP_REF (make -j$(make_jobs))"
warn_low_memory
# ardopcf 1.0.4.1.3's lib/rawhid/rawhid.c hands its CM108 handle (declared
# hid_device *, holding a file descriptor) to read/write/close. GCC 14
# (Debian 13) makes that an error; older compilers only warned, and the code
# works. Keep ardop's own CFLAGS and turn the error back into a warning.
make -C "$src" -j"$(make_jobs)" CFLAGS="-g -MMD -Wno-error=int-conversion" \
  || build_failed "ardopcf $ARDOP_REF"

install -D -m 755 "$src/ardopcf" "$ZL_PREFIX/bin/ardopcf"
mkdir -p "$ZL_PREFIX/share/doc/ardopcf"
cp -r "$src/docs/." "$ZL_PREFIX/share/doc/ardopcf/" 2>/dev/null || true

add_user_to_groups "$(target_user)" audio dialout plugdev gpio
say "Installed: $("$ZL_PREFIX/bin/ardopcf" -h 2>&1 | head -1)"
