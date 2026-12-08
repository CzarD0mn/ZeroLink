#!/usr/bin/env bash
# Install Pat, the Winlink client for Linux, from its official .deb release.
#   usage: install-pat.sh [--force]
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

force=0; [[ "${1:-}" == "--force" ]] && force=1

if command -v pat >/dev/null && [[ $force -eq 0 ]]; then
  have=$(pat version 2>/dev/null | grep -oE 'v[0-9]+\.[0-9]+\.[0-9]+' | head -1 || true)
  if [[ "$have" == "v$PAT_VERSION" ]]; then
    say "Pat $have already installed"
    exit 0
  fi
fi

arch=$(deb_arch)
case "$arch" in
  arm64|armhf|amd64|i386) ;;
  *) die "No Pat .deb for architecture '$arch'." ;;
esac

apt_install ca-certificates curl

deb="pat_${PAT_VERSION}_linux_${arch}.deb"
url="$PAT_RELEASE_URL/v$PAT_VERSION/$deb"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

say "Downloading $url"
curl -fSL --retry 3 -o "$tmp/$deb" "$url"
dpkg-deb --info "$tmp/$deb" >/dev/null || die "Downloaded file is not a valid .deb"

say "Installing $deb"
apt-get install -y -q "$tmp/$deb"

say "Installed: $(pat version)"
