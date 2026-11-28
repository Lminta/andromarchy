#!/usr/bin/bash
# The Android foreground service manages the session and wake lock. Update only
# the Arch guest through its fakeroot wrapper and installed pacman hooks.
set -euo pipefail

options=()
case "${1-}" in
  "") ;;
  -y) options+=(--noconfirm); shift ;;
  --check) options+=(--print --print-format '%n %v'); shift ;;
  -h|--help)
    echo "Usage: omarchy-update [-y | --check]"
    echo "Update the Arch guest, or use --check to preview its package plan."
    exit 0 ;;
  *) echo "Usage: omarchy-update [-y | --check]" >&2; exit 2 ;;
esac
if (( $# )); then
  echo "Usage: omarchy-update [-y | --check]" >&2
  exit 2
fi

if [[ ${options[0]-} == --print ]]; then
  # Use fresh repository metadata without changing the live sync databases.
  db=$(mktemp -d)
  trap 'rm -rf -- "$db"' EXIT
  cp -a /var/lib/pacman/local "$db/"
  /usr/local/bin/sudo env OMARCHY_UPDATE_PACMAN=1 /usr/bin/pacman -Syu --dbpath "$db/" "${options[@]}"
else
  # Package hooks can run before the ELF path fixup hook has run on new files.
  export LD_LIBRARY_PATH="${LD_LIBRARY_PATH:+$LD_LIBRARY_PATH:}$FAKECHROOT_BASE/usr/lib/systemd"
  # This guest has no systemd PID 1 for package hooks to talk to.
  export SYSTEMD_OFFLINE=1
  exec /usr/local/bin/sudo env OMARCHY_UPDATE_PACMAN=1 /usr/bin/pacman -Syu "${options[@]}"
fi
