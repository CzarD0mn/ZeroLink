#!/usr/bin/env bash
# Install Hamlib's rigctld for CAT PTT and frequency control (Pat ?freq=).
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

apt_install libhamlib-utils
add_user_to_groups "$(target_user)" dialout
say "Installed: $(rigctld --version 2>&1 | head -1)"
