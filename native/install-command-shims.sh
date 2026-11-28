#!/bin/bash
# Run from the guest builder or at guest startup. Put Android-compatible
# commands at the paths that callers use even with a restricted PATH.
set -euo pipefail

commands=(bwrap pkexec sudo systemctl systemd-cat systemd-run uwsm uwsm-app)
paths=(usr/bin/ldconfig)
for command in "${commands[@]}"; do
  if [[ ! -x /usr/local/bin/$command ]]; then
    printf 'andromarchy: missing command shim %s\n' "$command" >&2
    exit 1
  fi
  paths+=("usr/bin/$command")
done

policy=/etc/pacman.d/andromarchy-command-shims.conf
include="Include = $policy"
no_extract="NoExtract = ${paths[*]}"
no_upgrade="NoUpgrade = ${paths[*]}"
# NoUpgrade retains the old paths. NoExtract skips the incoming files.
if ! grep -Fxq "$no_extract" "$policy" 2>/dev/null || ! grep -Fxq "$no_upgrade" "$policy"; then
  printf '# Managed by Andromarchy. The guest supplies these commands.\n%s\n%s\n' \
    "$no_extract" "$no_upgrade" > "$policy"
fi
if ! grep -Fxq "$include" /etc/pacman.conf; then
  sed -i "/^\[options\]$/a $include" /etc/pacman.conf
fi

# Pacman hooks call systemd's offline tools before new ELF paths are fixed.
# The guest launcher reads these directories directly at process startup.
systemd_libs=/etc/ld.so.conf.d/andromarchy-systemd.conf
if ! grep -Fxq /usr/lib/systemd "$systemd_libs" 2>/dev/null; then
  mkdir -p "${systemd_libs%/*}"
  printf '%s\n' /usr/lib/systemd > "$systemd_libs"
fi

# The transaction protection hooks also restore these paths after package
# removals and when a transaction used a replacement pacman configuration.
manifest=/opt/lotfix/protect/command-shims.list
if ! cmp -s "$manifest" <(printf '/%s\n' "${paths[@]}"); then
  mkdir -p "${manifest%/*}"
  printf '/%s\n' "${paths[@]}" > "$manifest"
fi

for command in "${commands[@]}"; do
  target=../local/bin/$command
  [[ $(readlink "/usr/bin/$command") == "$target" ]] || ln -sfn "$target" "/usr/bin/$command"
done
# The launcher supplies library paths directly. Static ldconfig bypasses
# fakechroot and cannot write its cache on Android.
[[ $(readlink /usr/bin/ldconfig) == true ]] || ln -sfn true /usr/bin/ldconfig
