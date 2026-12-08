#!/usr/bin/env bash
# Use the Terminus 6x12 console font so ~53x14 characters fit the
# CardputerZero's 320x170 LCD (the default 8x16 font gives only 40x10).
#   usage: setup-console-font.sh [FONTSIZE]   e.g. 6x12 (default), 8x14, 8x16
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

size="${1:-6x12}"
apt_install console-setup
conf=/etc/default/console-setup
touch "$conf"
set_kv() {
  if grep -q "^$1=" "$conf"; then
    sed -i "s|^$1=.*|$1=\"$2\"|" "$conf"
  else
    echo "$1=\"$2\"" >> "$conf"
  fi
}
set_kv FONTFACE Terminus
set_kv FONTSIZE "$size"
say "Console font set to Terminus $size in $conf"
if command -v setupcon >/dev/null; then
  setupcon --force --save 2>/dev/null || warn "setupcon could not apply it now; it applies on reboot."
fi
