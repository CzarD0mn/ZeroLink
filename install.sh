#!/usr/bin/env bash
# Build and install ZeroLink on the CardputerZero (Debian 13 "trixie") or the
# uConsole. ZeroLink is for ARM devices only (arm64, or armhf).
#
#   sudo ./install.sh              build, then install to /usr/local
#   sudo ./install.sh --all        also install Pat + all modems (= Setup > Install everything)
#   sudo ./install.sh --hamlib-latest
#                                  also install Hamlib 4.7.2+ (QMX + X6200 models) from
#                                  Debian backports, or built from source if no repo has it;
#                                  with --all, in place of Debian's Hamlib
#   sudo ./install.sh --uninstall  remove ZeroLink (Pat, modems and settings stay)
#   PREFIX=/usr sudo -E ./install.sh
#
# ZeroLink is C (ncursesw, cJSON, libvterm, zlib). Building needs a compiler
# and the -dev packages; it takes about a minute on the CM0.
#
# On the CardputerZero (detected by its launcher or keypad keymap) this also
# adds the launcher entry, the console fonts the framebuffer mode draws
# with, and the video/input groups; the uConsole gets none of that.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
prefix="${PREFIX:-/usr/local}"

if [[ $EUID -ne 0 ]]; then
  exec sudo PREFIX="$prefix" bash "$0" "$@"
fi

mode=install; with_all=0; hamlib_latest=0
for a in "$@"; do
  case "$a" in
    --all) with_all=1 ;;
    --hamlib-latest) hamlib_latest=1 ;;
    --uninstall) mode=uninstall ;;
    -h|--help) sed -n '2,16p' "$0"; exit 0 ;;
    *) echo "unknown option $a" >&2; exit 2 ;;
  esac
done

# A ZeroLink installed from the .deb (or the CardputerZero store) owns the
# launcher entry; a source install on top would fight with it.
if [[ $mode == install ]] && dpkg-query -W -f='${Status}' zerolink 2>/dev/null | grep -q "install ok installed"; then
  echo "ZeroLink $(dpkg-query -W -f='${Version}' zerolink) is installed as a Debian package." >&2
  echo "Install a newer .deb instead (make deb), or remove the package first: sudo apt remove zerolink" >&2
  exit 1
fi

case "$(dpkg --print-architecture 2>/dev/null)" in
  arm64|armhf) ;;
  *) [[ $mode == uninstall ]] || {
       echo "ZeroLink is for ARM devices (CardputerZero, uConsole); this machine is $(dpkg --print-architecture 2>/dev/null || uname -m)." >&2
       exit 1
     } ;;
esac

if [[ $mode == uninstall ]]; then
  make -C "$here" PREFIX="$prefix" uninstall
  echo "ZeroLink removed. Pat, the modems and your settings (~/.config/zerolink) were left in place."
  exit 0
fi

export DEBIAN_FRONTEND=noninteractive
need=()
is_cardputer() { [[ -d /usr/share/APPLaunch || -f /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map ]]; }
pkgs=(build-essential pkg-config libncurses-dev libcjson-dev libvterm-dev zlib1g-dev alsa-utils)
if is_cardputer; then pkgs+=(console-setup-linux); fi   # Terminus fonts for the LCD/HDMI
for pkg in "${pkgs[@]}"; do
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

if is_cardputer; then
  # The launcher starts ZeroLink without a terminal: it draws on the
  # framebuffer (video) and reads the keypad (input) itself.
  u="${SUDO_USER:-}"
  if [[ -n "$u" && "$u" != root ]]; then
    for g in video input; do
      if getent group "$g" >/dev/null && ! id -nG "$u" | tr ' ' '\n' | grep -qx "$g"; then
        usermod -aG "$g" "$u" && echo "==> Added $u to $g (reboot to apply)"
      fi
    done
  fi
  if systemctl list-unit-files APPLaunch.service >/dev/null 2>&1; then
    systemctl restart APPLaunch.service || true   # show ZeroLink in the launcher now
  fi
fi

scripts="$prefix/share/zerolink/scripts"
if [[ $with_all -eq 1 && $hamlib_latest -eq 1 ]]; then
  bash "$scripts/install-all.sh" --hamlib-latest
elif [[ $with_all -eq 1 ]]; then
  bash "$scripts/install-all.sh"
elif [[ $hamlib_latest -eq 1 ]]; then
  bash "$scripts/install-hamlib.sh" --latest
fi

echo
if is_cardputer; then
  echo "Open ZeroLink from the launcher (hold esc for a second to exit),"
  echo "or run 'zerolink' over SSH / on the console."
else
  echo "Run 'zerolink' to start (or 'zerolink --demo' to look around first)."
fi
