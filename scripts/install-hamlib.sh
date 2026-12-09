#!/usr/bin/env bash
# Install Hamlib's rigctld for CAT control (PTT, frequency, data mode).
#   usage: install-hamlib.sh [--latest] [--source] [--force] [--remove-source]
#
#   (no option)      Debian's libhamlib-utils, whatever version the OS has.
#   --latest         Hamlib $HAMLIB_VERSION or newer (scripts/versions.env) from
#                    Debian: trixie-backports on Debian 13 (added to apt if it
#                    is not there), the normal archive on newer releases. If no
#                    repository has it, the pinned release is built from source.
#                    Fails unless the result lists every model in
#                    HAMLIB_REQUIRED_MODELS (QRP Labs QMX 2057, Xiegu X6200 3091).
#   --source         --latest, but skip apt: build the pinned release into
#                    /opt/zerolink/hamlib (30+ minutes on a CardputerZero).
#   --force          reinstall even if a good Hamlib is already there.
#   --remove-source  remove a Hamlib built by --source (Debian's is used again).
#
# A source build keeps its own libhamlib (RUNPATH), so Debian's libhamlib4,
# which Dire Wolf links, is left alone.
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

latest=0; source_only=0; force=0; remove=0
for a in "$@"; do
  case "$a" in
    --latest) latest=1 ;;
    --source) latest=1; source_only=1 ;;
    --force) force=1 ;;
    --remove-source) remove=1 ;;
    -h|--help) sed -n '2,19p' "$0" | sed "s/\$HAMLIB_VERSION/$HAMLIB_VERSION/"; exit 0 ;;
    *) die "Unknown option '$a' (see --help)" ;;
  esac
done

HL_OPT="${ZL_HAMLIB_DIR:-/opt/zerolink/hamlib}"   # source builds: $HL_OPT-<version>, $HL_OPT links to it
BPO_LIST=/etc/apt/sources.list.d/zerolink-trixie-backports.sources

hl_name() {
  case "$1" in
    2057) echo "QRP Labs QMX (2057)" ;;
    3091) echo "Xiegu X6200 (3091)" ;;
    *) echo "model $1" ;;
  esac
}

# Hamlib version of a rigctld ("4.7.2"), empty if it does not run.
hl_version() {
  "$1" --version 2>/dev/null | awk '{for (i = 1; i < NF; i++) if ($i == "Hamlib") {print $(i + 1); exit}}'
}

# The models from HAMLIB_REQUIRED_MODELS that a rigctld does not list.
hl_missing() {
  local list m out=()
  list=$("$1" -l 2>/dev/null | awk '$1 ~ /^[0-9]+$/ {print $1}') || true
  for m in $HAMLIB_REQUIRED_MODELS; do
    grep -qx "$m" <<<"$list" || out+=("$m")
  done
  echo "${out[*]}"
}

# True when a rigctld is HAMLIB_VERSION or newer and has every required model.
hl_good() {
  local v
  [[ -x "$1" ]] || return 1
  v=$(hl_version "$1")
  [[ -n "$v" ]] && dpkg --compare-versions "$v" ge "$HAMLIB_VERSION" && [[ -z "$(hl_missing "$1")" ]]
}

hl_describe() {
  local v missing m has=""
  v=$(hl_version "$1")
  missing=$(hl_missing "$1")
  for m in $HAMLIB_REQUIRED_MODELS; do
    [[ " $missing " == *" $m "* ]] || has+="${has:+, }$(hl_name "$m")"
  done
  echo "Hamlib ${v:-?} ($1), has: ${has:-none of the required models}"
}

# A link in $ZL_PREFIX/bin that a source build made.
ours() { [[ -L "$1" && "$(readlink "$1")" == "$HL_OPT"/* ]]; }

remove_source_build() {
  local t removed=0
  for t in "$ZL_PREFIX"/bin/*; do
    if ours "$t"; then rm -f "$t"; removed=1; fi
  done
  if [[ -e "$HL_OPT" || -n "$(compgen -G "$HL_OPT-*")" ]]; then
    rm -rf "$HL_OPT" "$HL_OPT"-*
    removed=1
  fi
  rmdir "$(dirname "$HL_OPT")" 2>/dev/null || true
  [[ $removed -eq 1 ]] && say "Removed the Hamlib built from source"
  return 0
}

# Debian 13: make trixie-backports available to apt. Backports never
# install by themselves (NotAutomatic); only with -t trixie-backports.
ensure_backports() {
  if grep -rqsE '^[^#]*trixie-backports' /etc/apt/sources.list /etc/apt/sources.list.d/; then
    return 0
  fi
  local key=/usr/share/keyrings/debian-archive-keyring.gpg
  [[ -f "$key" ]] || apt_install debian-archive-keyring || return 1
  say "Adding Debian trixie-backports to apt ($BPO_LIST)"
  cat >"$BPO_LIST" <<EOF
# Added by ZeroLink (install-hamlib.sh --latest) for Hamlib $HAMLIB_VERSION.
# Packages come from here only when asked for: apt-get install -t trixie-backports
Types: deb
URIs: http://deb.debian.org/debian
Suites: trixie-backports
Components: main
Signed-By: $key
EOF
}

# The newest Hamlib the OS's repositories have. 0 if it is good enough.
apt_latest() {
  local codename="" target=()
  if [[ -r /etc/os-release ]]; then
    # shellcheck disable=SC1091
    codename=$(. /etc/os-release && echo "${VERSION_CODENAME:-}")
  fi
  if [[ "$codename" == trixie ]]; then
    ensure_backports || return 1
    target=(-t trixie-backports)
  fi
  export DEBIAN_FRONTEND=noninteractive
  say "Updating package lists"
  apt-get update -q || return 1
  _apt_updated=1
  say "Installing the newest Hamlib from ${target[1]:-the Debian repositories}"
  apt-get install -y -q --no-install-recommends "${target[@]}" libhamlib-utils || return 1
  hl_good /usr/bin/rigctld && return 0
  warn "The repositories have Hamlib $(hl_version /usr/bin/rigctld), not $HAMLIB_VERSION with $(
    for m in $HAMLIB_REQUIRED_MODELS; do printf '%s, ' "$(hl_name "$m")"; done | sed 's/, $//')."
  return 1
}

# Build the pinned release into $HL_OPT-<version> and link its tools into
# $ZL_PREFIX/bin, ahead of Debian's in PATH.
build_source() {
  warn_low_memory
  apt_install build-essential pkg-config ca-certificates curl libusb-1.0-0-dev libreadline-dev
  local tgz="$ZL_BUILD_DIR/hamlib-$HAMLIB_VERSION.tar.gz"
  local src="$ZL_BUILD_DIR/hamlib-$HAMLIB_VERSION"
  local dest="$HL_OPT-$HAMLIB_VERSION"
  mkdir -p "$ZL_BUILD_DIR"
  say "Downloading $HAMLIB_URL"
  curl -fSL --retry 3 -o "$tgz.part" "$HAMLIB_URL"
  if ! echo "$HAMLIB_SHA256  $tgz.part" | sha256sum -c --quiet - >/dev/null 2>&1; then
    rm -f "$tgz.part"
    die "Checksum mismatch for $HAMLIB_URL (expected $HAMLIB_SHA256)"
  fi
  mv "$tgz.part" "$tgz"
  rm -rf "$src"
  tar -xzf "$tgz" -C "$ZL_BUILD_DIR"
  [[ -x "$src/configure" ]] || die "Unexpected tarball layout (no $src/configure)"
  mkdir -p "$src/build"
  say "Configuring Hamlib $HAMLIB_VERSION"
  (cd "$src/build" && ../configure --prefix="$dest" --disable-static --without-cxx-binding \
    --without-indi --without-xml-support --disable-html-matrix \
    LDFLAGS="-Wl,-rpath,$dest/lib" >configure.log 2>&1) \
    || die "configure failed; see $src/build/configure.log"
  say "Building Hamlib $HAMLIB_VERSION (make -j$(make_jobs); 30+ minutes on a CardputerZero)"
  make -C "$src/build" -j"$(make_jobs)" >/dev/null || build_failed "Hamlib $HAMLIB_VERSION"
  rm -rf "$dest"
  make -C "$src/build" install >/dev/null
  hl_good "$dest/bin/rigctld" || die "The Hamlib $HAMLIB_VERSION build lacks: $(hl_missing "$dest/bin/rigctld")"

  # Only the new version stays.
  local old
  for old in "$HL_OPT"-*; do
    [[ "$old" != "$dest" && -d "$old" ]] && rm -rf "$old"
  done
  ln -sfn "$dest" "$HL_OPT"
  mkdir -p "$ZL_PREFIX/bin"
  local f t
  for f in "$HL_OPT"/bin/*; do
    t="$ZL_PREFIX/bin/$(basename "$f")"
    if [[ -e "$t" || -L "$t" ]] && ! ours "$t"; then
      warn "Leaving $t alone (not installed by ZeroLink)"
      continue
    fi
    ln -sfn "$f" "$t"
  done
  rm -rf "$src" "$tgz"
  say "Installed Hamlib $HAMLIB_VERSION in $dest, tools linked into $ZL_PREFIX/bin"
}

if [[ $remove -eq 1 ]]; then
  remove_source_build
  if command -v rigctld >/dev/null; then say "Now: $(hl_describe "$(command -v rigctld)")"; fi
  exit 0
fi

if [[ $latest -eq 0 ]]; then
  apt_install libhamlib-utils
  add_user_to_groups "$(target_user)" dialout
  rig=$(command -v rigctld) || die "rigctld not found after installing libhamlib-utils"
  say "Installed: $(hl_describe "$rig")"
  missing=$(hl_missing "$rig")
  if [[ -n "$missing" ]]; then
    for m in $missing; do warn "This Hamlib has no $(hl_name "$m") model; ZeroLink uses the older backend instead."; done
    warn "For Hamlib $HAMLIB_VERSION: $0 --latest (in ZeroLink: Setup > Hamlib $HAMLIB_VERSION)."
  fi
  exit 0
fi

cur=$(command -v rigctld || true)
if [[ $force -eq 0 && -n "$cur" ]] && hl_good "$cur"; then
  say "Already installed: $(hl_describe "$cur")"
  add_user_to_groups "$(target_user)" dialout
  exit 0
fi

done_apt=0
if [[ $source_only -eq 0 ]] && apt_latest; then
  done_apt=1
  remove_source_build   # Debian's is good: don't let an older build hide it
fi
if [[ $done_apt -eq 0 ]]; then
  [[ $source_only -eq 1 ]] || say "Building Hamlib $HAMLIB_VERSION from source instead"
  build_source
fi
add_user_to_groups "$(target_user)" dialout
hash -r
rig=$(command -v rigctld) || die "rigctld is not in PATH"
if ! hl_good "$rig"; then
  die "$rig is not Hamlib $HAMLIB_VERSION with the required models: $(hl_describe "$rig"). Is $ZL_PREFIX/bin before /usr/bin in PATH?"
fi
say "Installed: $(hl_describe "$rig")"
