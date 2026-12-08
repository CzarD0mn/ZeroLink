#!/usr/bin/env bash
# Install the AX.25 packet stack: Dire Wolf soft TNC (Pat talks to it over
# AGWPE on port 8000) plus the Linux kernel AX.25 tools for later use.
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

apt_install direwolf ax25-tools ax25-apps alsa-utils

# Debian's direwolf package may enable a system service with its own config;
# ZeroLink runs Dire Wolf itself with a generated config, so keep it off.
if systemctl list-unit-files direwolf.service >/dev/null 2>&1; then
  systemctl disable --now direwolf.service >/dev/null 2>&1 || true
fi

add_user_to_groups "$(target_user)" audio dialout plugdev gpio
say "Installed: $(direwolf -u 2>&1 | grep -i -m1 'version' || echo direwolf)"
