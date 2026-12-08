#!/usr/bin/env bash
# Install everything ZeroLink uses, or just the named components.
#   usage: install-all.sh [permissions pat hamlib ax25 ardop mercury font display]
# With no arguments: the radio stack (font and display are optional extras).
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

here="$(cd "$(dirname "$0")" && pwd)"
declare -A script=(
  [permissions]=setup-permissions.sh [pat]=install-pat.sh [hamlib]=install-hamlib.sh
  [ax25]=install-ax25.sh [ardop]=install-ardop.sh [mercury]=install-mercury.sh
  [font]=setup-console-font.sh [display]=setup-display.sh
)
if [[ $# -gt 0 ]]; then parts=("$@"); else parts=(permissions pat hamlib ax25 ardop mercury); fi

failed=()
for p in "${parts[@]}"; do
  [[ -n "${script[$p]:-}" ]] || die "Unknown component '$p'"
  say "---- $p ----"
  if ! bash "$here/${script[$p]}"; then
    warn "$p failed"
    failed+=("$p")
  fi
done

if [[ ${#failed[@]} -gt 0 ]]; then
  die "Failed: ${failed[*]}"
fi
say "All done."
