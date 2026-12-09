#!/usr/bin/env bash
# Shared helpers for the ZeroLink install scripts. Source, don't run.

set -euo pipefail

ZL_SCRIPTS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=../versions.env
source "${ZEROLINK_VERSIONS_FILE:-$ZL_SCRIPTS_DIR/versions.env}"

ZL_PREFIX="${ZL_PREFIX:-/usr/local}"
ZL_BUILD_DIR="${ZL_BUILD_DIR:-/var/cache/zerolink/build}"

if [[ -t 1 ]]; then
  _b=$'\e[1m'; _g=$'\e[32m'; _y=$'\e[33m'; _r=$'\e[31m'; _n=$'\e[0m'
else
  _b=""; _g=""; _y=""; _r=""; _n=""
fi

say()  { printf '%s==>%s %s\n' "$_b$_g" "$_n" "$*"; }
warn() { printf '%s!!%s  %s\n' "$_b$_y" "$_n" "$*" >&2; }
die()  { printf '%sxx%s  %s\n' "$_b$_r" "$_n" "$*" >&2; exit 1; }

# Re-run the calling script as root via sudo, keeping its arguments.
need_root() {
  if [[ $EUID -ne 0 ]]; then
    command -v sudo >/dev/null || die "Run this script as root (sudo not found)."
    exec sudo --preserve-env=ZEROLINK_VERSIONS_FILE,ZL_PREFIX,ZL_BUILD_DIR \
      bash "$0" "$@"
  fi
}

# The non-root user the tools are being installed for.
target_user() {
  if [[ -n "${SUDO_USER:-}" && "${SUDO_USER}" != "root" ]]; then
    echo "$SUDO_USER"
  else
    logname 2>/dev/null || echo root
  fi
}

# Debian architecture name: arm64 (CardputerZero, uConsole) or armhf.
deb_arch() { dpkg --print-architecture; }

# ZeroLink targets ARM devices only: the CardputerZero and the uConsole.
is_arm() { case "$(deb_arch)" in arm64|armhf) return 0 ;; *) return 1 ;; esac; }

check_os() {
  is_arm || die "ZeroLink is for ARM devices (CardputerZero, uConsole); this machine is $(deb_arch)."
  if [[ -r /etc/os-release ]]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    if [[ "${VERSION_CODENAME:-}" != "trixie" ]]; then
      warn "ZeroLink targets Debian 13 (trixie); this is ${PRETTY_NAME:-unknown}. Continuing."
    fi
  fi
  command -v apt-get >/dev/null || die "apt-get not found; a Debian-based OS is required."
}

_apt_updated=0
apt_install() {
  export DEBIAN_FRONTEND=noninteractive
  local missing=()
  for pkg in "$@"; do
    dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q "install ok installed" \
      || missing+=("$pkg")
  done
  [[ ${#missing[@]} -eq 0 ]] && return 0
  if [[ $_apt_updated -eq 0 ]]; then
    say "Updating package lists"
    apt-get update -q
    _apt_updated=1
  fi
  say "Installing packages: ${missing[*]}"
  apt-get install -y -q --no-install-recommends "${missing[@]}"
}

mem_total_mb() { awk '/^MemTotal:/ {print int($2/1024)}' /proc/meminfo; }
swap_total_mb() { awk '/^SwapTotal:/ {print int($2/1024)}' /proc/meminfo; }

# Parallel make jobs that will not run a 512 MB CardputerZero out of memory.
make_jobs() {
  local mem; mem=$(mem_total_mb)
  local cpus; cpus=$(nproc)
  local jobs=$(( mem / 700 ))
  (( jobs < 1 )) && jobs=1
  (( jobs > cpus )) && jobs=$cpus
  echo "$jobs"
}

warn_low_memory() {
  local mem swap; mem=$(mem_total_mb); swap=$(swap_total_mb)
  if (( mem < 1024 && mem + swap < 1024 )); then
    warn "Only ${mem} MB RAM and ${swap} MB swap. Large builds may run out of memory;"
    warn "if this one does, the message at the end says how to add swap."
  fi
}

# After a failed build: say whether the kernel killed the compiler for lack
# of memory (the usual cause on a 512 MB CardputerZero), then fail.
build_failed() {
  local what="$1"
  warn "Building $what failed."
  if dmesg 2>/dev/null | tail -n 200 | grep -qiE 'out of memory|oom-kill|killed process'; then
    warn "The kernel ran out of memory and killed the compiler ($(mem_total_mb) MB RAM,"
    warn "$(swap_total_mb) MB swap). Add a temporary swap file and run the install again:"
    warn "  sudo fallocate -l 1G /var/tmp/zerolink.swap && sudo chmod 600 /var/tmp/zerolink.swap"
    warn "  sudo mkswap /var/tmp/zerolink.swap && sudo swapon /var/tmp/zerolink.swap"
    warn "(afterwards: sudo swapoff /var/tmp/zerolink.swap && sudo rm /var/tmp/zerolink.swap)"
  fi
  die "See the output above (also kept in ~/.local/state/zerolink/logs/)."
}

# Fresh shallow checkout of a tag/branch into $ZL_BUILD_DIR/<name>.
git_checkout() {
  local repo="$1" ref="$2" name="$3"
  local dir="$ZL_BUILD_DIR/$name"
  mkdir -p "$ZL_BUILD_DIR"
  rm -rf "$dir"
  say "Fetching $name $ref from $repo" >&2
  # In $(...) errexit doesn't apply: fail here, or a failed download would
  # be reported as a failed build.
  git clone --quiet --depth 1 --branch "$ref" "$repo" "$dir" >&2 \
    || die "Could not download $name $ref from $repo (network or DNS?)"
  echo "$dir"
}

# The M5Stack CardputerZero: its launcher (APPLaunch) or its keypad keymap.
is_cardputer() {
  [[ -d /usr/share/APPLaunch || -f /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map ]]
}

add_user_to_groups() {
  local user="$1"; shift
  [[ "$user" == "root" ]] && return 0
  for g in "$@"; do
    if getent group "$g" >/dev/null; then
      if id -nG "$user" | tr ' ' '\n' | grep -qx "$g"; then
        continue
      fi
      usermod -aG "$g" "$user" && say "Added $user to group $g (log out and back in)"
    fi
  done
}
