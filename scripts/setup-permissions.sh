#!/usr/bin/env bash
# Give the ZeroLink user access to sound cards, serial ports, GPIO and
# CM108/CM119 HID devices (used for PTT by AIOC and similar interfaces).
# On the CardputerZero also the framebuffer (video) and keyboard (input),
# which ZeroLink reads directly when it runs from the launcher.
source "$(dirname "$0")/lib/common.sh"
need_root "$@"

user=$(target_user)
add_user_to_groups "$user" audio dialout plugdev gpio
if is_cardputer; then
  add_user_to_groups "$user" video input
fi

rule=/etc/udev/rules.d/90-zerolink-cm108.rules
mkdir -p "$(dirname "$rule")"
cat > "$rule" <<'RULES'
# ZeroLink: let the plugdev group key PTT on CM108/CM119-class USB sound chips.
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="0d8c", MODE="0660", GROUP="plugdev"
# AIOC (All-In-One Cable)
SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="7388", MODE="0660", GROUP="plugdev"
RULES
say "Wrote $rule"
if command -v udevadm >/dev/null; then
  if udevadm control --reload-rules; then
    udevadm trigger --subsystem-match=hidraw || true
  fi
fi
say "Done. Log out and back in for new group memberships to apply."
