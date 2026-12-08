#!/usr/bin/env bash
# Install ZeroLink on the CardputerZero (Debian 13 "trixie").
#
#   sudo ./install.sh            copy ZeroLink to /opt/zerolink, add `zerolink` command
#   sudo ./install.sh --dev      link the command to this checkout instead (for hacking)
#   sudo ./install.sh --all      also install Pat + all modems (same as Setup > Install everything)
#   sudo ./install.sh --uninstall
#
# ZeroLink itself is pure Python 3 standard library: no pip, no venv.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
dest=/opt/zerolink
bin=/usr/local/bin/zerolink

if [[ $EUID -ne 0 ]]; then
  exec sudo bash "$0" "$@"
fi

mode=copy; with_all=0
for a in "$@"; do
  case "$a" in
    --dev) mode=dev ;;
    --all) with_all=1 ;;
    --uninstall) mode=uninstall ;;
    -h|--help) sed -n '2,10p' "$0"; exit 0 ;;
    *) echo "unknown option $a" >&2; exit 2 ;;
  esac
done

if [[ $mode == uninstall ]]; then
  rm -f "$bin"
  rm -rf "$dest"
  echo "ZeroLink removed. Pat, the modems and your settings (~/.config/zerolink) were left in place."
  exit 0
fi

export DEBIAN_FRONTEND=noninteractive
need=()
for pkg in python3 alsa-utils; do
  dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q "install ok installed" || need+=("$pkg")
done
if [[ ${#need[@]} -gt 0 ]]; then
  apt-get update -q
  apt-get install -y -q --no-install-recommends "${need[@]}"
fi

if [[ $mode == dev ]]; then
  root="$here"
else
  rm -rf "$dest"
  mkdir -p "$dest"
  cp -r "$here/zerolink" "$here/scripts" "$dest/"
  cp "$here/README.md" "$dest/" 2>/dev/null || true
  find "$dest" -name '__pycache__' -prune -exec rm -rf {} +
  chmod +x "$dest"/scripts/*.sh
  root="$dest"
fi

cat > "$bin" <<WRAP
#!/bin/sh
# ZeroLink launcher (installed by install.sh)
export PYTHONPATH="$root\${PYTHONPATH:+:\$PYTHONPATH}"
exec python3 -m zerolink "\$@"
WRAP
chmod 755 "$bin"
echo "Installed: $bin -> $root"

if [[ $with_all -eq 1 ]]; then
  bash "$root/scripts/install-all.sh"
fi

echo
echo "Run 'zerolink' to start (or 'zerolink --demo' to look around first)."
