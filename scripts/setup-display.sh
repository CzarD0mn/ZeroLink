#!/usr/bin/env bash
# EXPERIMENTAL: move the text console to an external display when one is
# plugged in, and back to the built-in LCD when it is removed.
#
# The CardputerZero's console lives on its LCD framebuffer. Plugging in HDMI
# gives a second framebuffer, but the console stays on the LCD. This installs
#   /usr/local/sbin/zerolink-display   picks the framebuffer and runs con2fbmap
#   a udev rule                        runs it on every display hotplug event
# ZeroLink itself notices the new terminal size and switches to its large
# layout on its own; this script only moves the console.
#
#   usage: setup-display.sh            install
#          setup-display.sh --remove   uninstall
#          zerolink-display status     show what it detects (after install)
#
# Overrides go in /etc/default/zerolink-display:
#   LCD_FB=1    framebuffer number of the built-in screen
#   EXT_FB=0    framebuffer number of the external display
#   TTYS="1 2 3 4 5 6"
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

bin=/usr/local/sbin/zerolink-display
rule=/etc/udev/rules.d/90-zerolink-display.rules

if [[ "${1:-}" == "--remove" ]]; then
  rm -f "$bin" "$rule"
  if command -v udevadm >/dev/null; then udevadm control --reload-rules 2>/dev/null || true; fi
  say "Display helper removed."
  exit 0
fi

apt_install fbset   # provides con2fbmap

cat > "$bin" <<'EOF'
#!/bin/sh
# Installed by ZeroLink's setup-display.sh. Moves the text consoles to an
# external display's framebuffer while one is connected.
LCD_FB="" EXT_FB="" TTYS="1 2 3 4 5 6"
# shellcheck source=/dev/null
[ -r /etc/default/zerolink-display ] && . /etc/default/zerolink-display

# The framebuffer that belongs to DRM card $1 (same underlying device).
fb_of_card() {
  dev=$(readlink -f "/sys/class/drm/$1/device" 2>/dev/null) || return 1
  for fb in /sys/class/graphics/fb[0-9]*; do
    [ -e "$fb" ] || continue
    if [ "$(readlink -f "$fb/device" 2>/dev/null)" = "$dev" ]; then
      echo "${fb##*/fb}"; return 0
    fi
  done
  return 1
}

# Connected external connector -> its card's framebuffer.
ext_connected=""
for st in /sys/class/drm/card*-HDMI-*/status /sys/class/drm/card*-DP-*/status; do
  [ -r "$st" ] || continue
  if [ "$(cat "$st")" = connected ]; then
    conn=${st%/status}; conn=${conn##*/}
    ext_connected=$conn
    [ -n "$EXT_FB" ] || EXT_FB=$(fb_of_card "${conn%%-*}")
    break
  fi
done

# The LCD: a framebuffer with no HDMI/DP connector on its card.
if [ -z "$LCD_FB" ]; then
  for fb in /sys/class/graphics/fb[0-9]*; do
    [ -e "$fb" ] || continue
    n=${fb##*/fb}
    dev=$(readlink -f "$fb/device" 2>/dev/null)
    external=0
    for c in /sys/class/drm/card*-HDMI-* /sys/class/drm/card*-DP-*; do
      [ -e "$c" ] || continue
      card=${c##*/}; card=${card%%-*}
      [ "$(readlink -f "/sys/class/drm/$card/device" 2>/dev/null)" = "$dev" ] && external=1
    done
    if [ "$external" = 0 ]; then LCD_FB=$n; break; fi
  done
fi

if [ "${1:-}" = status ]; then
  echo "external display: ${ext_connected:-none}"
  echo "external framebuffer: ${EXT_FB:-unknown}"
  echo "LCD framebuffer: ${LCD_FB:-unknown}"
  for fb in /sys/class/graphics/fb[0-9]*; do
    [ -e "$fb" ] && echo "  ${fb##*/}: $(cat "$fb/name" 2>/dev/null)"
  done
  exit 0
fi

if [ -n "$ext_connected" ] && [ -n "$EXT_FB" ]; then target=$EXT_FB; else target=$LCD_FB; fi
[ -n "$target" ] || exit 0
for t in $TTYS; do con2fbmap "$t" "$target" 2>/dev/null; done
logger -t zerolink-display "console on fb$target (external: ${ext_connected:-none})" 2>/dev/null
exit 0
EOF
chmod 755 "$bin"

mkdir -p "$(dirname "$rule")"
cat > "$rule" <<EOF
# Installed by ZeroLink: follow display hotplug with the text console.
ACTION=="change", SUBSYSTEM=="drm", RUN+="$bin"
EOF
if command -v udevadm >/dev/null; then
  udevadm control --reload-rules 2>/dev/null || true
fi

say "Display helper installed ($bin)."
"$bin" status || true
"$bin" || true
say "Plug in or remove a display to test. Undo with: $0 --remove"
