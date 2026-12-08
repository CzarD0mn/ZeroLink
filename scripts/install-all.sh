#!/usr/bin/env bash
# Install everything ZeroLink uses, or just the named components.
#   usage: install-all.sh [--hamlib-latest] [permissions pat hamlib hamlib-latest ax25 ardop mercury]
#
#   hamlib         Debian's Hamlib (rigctld)
#   hamlib-latest  Hamlib 4.7.2 or newer, with the QMX and X6200 models
#                  (install-hamlib.sh --latest)
#   --hamlib-latest  install hamlib-latest in place of hamlib
source "$(dirname "$0")/lib/common.sh"
need_root "$@"
check_os

here="$(cd "$(dirname "$0")" && pwd)"
declare -A script=(
  [permissions]=setup-permissions.sh [pat]=install-pat.sh [hamlib]=install-hamlib.sh
  [hamlib-latest]="install-hamlib.sh --latest"
  [ax25]=install-ax25.sh [ardop]=install-ardop.sh [mercury]=install-mercury.sh
)
latest=0; parts=()
for a in "$@"; do
  case "$a" in
    --hamlib-latest) latest=1 ;;
    *) parts+=("$a") ;;
  esac
done
[[ ${#parts[@]} -gt 0 ]] || parts=(permissions pat hamlib ax25 ardop mercury)
if [[ $latest -eq 1 ]]; then
  for i in "${!parts[@]}"; do [[ "${parts[$i]}" == hamlib ]] && parts[i]=hamlib-latest; done
fi

failed=()
for p in "${parts[@]}"; do
  [[ -n "${script[$p]:-}" ]] || die "Unknown component '$p'"
  read -ra cmd <<<"${script[$p]}"
  say "---- $p ----"
  if ! bash "$here/${cmd[0]}" "${cmd[@]:1}"; then
    warn "$p failed"
    failed+=("$p")
  fi
done

if [[ ${#failed[@]} -gt 0 ]]; then
  die "Failed: ${failed[*]}"
fi
say "All done."
