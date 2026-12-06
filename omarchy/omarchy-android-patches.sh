#!/bin/bash
# /usr/local/bin/omarchy-android-patches: configure the Omarchy checkout in /usr/share/omarchy for Android.
# Run by install-omarchy-android.sh and available through the post-update hook. Idempotent.
O=${OMARCHY_PATH:-/usr/share/omarchy}
[ -d "$O/bin" ] || exit 0

# A clone made on Windows has CRLF line endings, which break every omarchy-* script.
grep -rlIZ $'\r' "$O" | xargs -0 -r sed -i --follow-symlinks 's/\r$//' || true

patch_command() {
  local file line=$2
  for file in "$O/bin/$1" "/usr/bin/$1"; do
    if [ -f "$file" ] && ! grep -Fxq "$line" "$file"; then
      sed -i --follow-symlinks "1a $line" "$file"
    fi
  done
}

# Older Andromarchy images use an Arch package update. ISO installs have
# Omarchy's own signed repository and follow its package and migration flow.
if [ -f /opt/lotfix/omarchy-iso ]; then
  patch_command omarchy-update 'if [[ ${ANDROMARCHY:-} == 1 && ${1:-} == --check ]]; then exec /usr/local/bin/andromarchy-update --check; fi'
  patch_command omarchy-update-pacman 'if [[ ${ANDROMARCHY:-} == 1 ]]; then export SYSTEMD_OFFLINE=1; fi'
  # Android's SessionService holds a wake lock, and the guest has no PC
  # boot chain or Btrfs snapshots after it is restored to Android storage.
  patch_command omarchy-update-stay-awake 'if [[ ${ANDROMARCHY:-} == 1 ]]; then exit 0; fi'
  patch_command omarchy-update-boot 'if [[ ${ANDROMARCHY:-} == 1 ]]; then exit 0; fi'
  patch_command omarchy-update-restart 'if [[ ${ANDROMARCHY:-} == 1 && ${1:-} == --reboot-only ]]; then exit 0; fi'
  patch_command omarchy-snapshot 'if [[ ${ANDROMARCHY:-} == 1 && ${1:-} == create ]]; then exit 127; fi'

  # The guest sandbox is the Android app UID. Pacman's Linux sandbox and
  # mount-table space check cannot run under that UID.
  grep -qxF DisableSandbox /etc/pacman.conf ||
    sed -i --follow-symlinks '/^\[options\]$/a DisableSandbox' /etc/pacman.conf
  sed -i --follow-symlinks 's/^CheckSpace$/#CheckSpace/' /etc/pacman.conf
  abi_holds='IgnorePkg = hyprland aquamarine hyprtoolkit hyprland-guiutils hyprgraphics hyprutils hyprlang hyprcursor hyprwire libjxl'
  # The packaged title-bar plugin requires an exact Hyprland version.
  titlebar_hold='IgnorePkg = omarchy-hyprland-titlebars'
  if ! grep -Fxq "$titlebar_hold" /etc/pacman.conf; then
    sed -i --follow-symlinks "/^\[options\]$/a $titlebar_hold" /etc/pacman.conf
  fi

  # The Android sudo shim does not use sudoers grants. The upstream revocation
  # helper rejects our loader in /proc, so let ALPM proceed only if no grants
  # exist. Keep the upstream triggers and AbortOnFail.
  revoke_hook=05-omarchy-passwordless-revoke.hook
  upstream_hook="/usr/share/libalpm/hooks/$revoke_hook"
  guest_hook="/etc/pacman.d/hooks/$revoke_hook"
  guest_description='Description = Checking for unsupported Omarchy sudo grants...'
  if [[ -f $upstream_hook ]] && grep -Fxq 'Exec = /usr/bin/omarchy-sudo-passwordless __package-removing' "$upstream_hook"; then
    sed -e "s/^Description = .*/$guest_description/" \
        -e 's|^Exec = .*|Exec = /usr/bin/find -H /etc/sudoers.d -maxdepth 1 -name 99-omarchy-*nopasswd-* -exec /usr/bin/false {} +|' \
        "$upstream_hook" > "$guest_hook"
  elif [[ -f $guest_hook ]] && grep -Fxq "$guest_description" "$guest_hook"; then
    rm -f -- "$guest_hook"
  fi
else
  abi_holds='IgnorePkg = hyprtoolkit hyprland-guiutils hyprgraphics libjxl'
fi
if [ ! -f /opt/lotfix/omarchy-iso ] && [ -f "$O/bin/omarchy-update" ] &&
    ! grep -qF 'exec /usr/local/bin/andromarchy-update' "$O/bin/omarchy-update"; then
  sed -i --follow-symlinks '1a if [[ ${ANDROMARCHY:-} == 1 ]]; then exec /usr/local/bin/andromarchy-update "$@"; fi' "$O/bin/omarchy-update"
fi

# Omarchy can regenerate links during first-login provisioning or tool updates.
if [[ -x /opt/lotfix/repair-mise-shims ]]; then
  mise_setup="$O/install/user/mise.sh"
  mise_repair='[[ ${ANDROMARCHY:-} != 1 ]] || /opt/lotfix/repair-mise-shims'
  if [[ -f $mise_setup ]] && ! grep -Fxq "$mise_repair" "$mise_setup"; then
    printf '\n%s\n' "$mise_repair" >> "$mise_setup"
  fi
  patch_command omarchy-update-mise 'if [[ ${ANDROMARCHY:-} == 1 ]]; then trap /opt/lotfix/repair-mise-shims EXIT; fi'
fi

# Keep the dependencies of the patched Aquamarine/Hyprland stack on compatible
# ABIs. Revisit this set when rebuilding the compositor against newer libraries.
if ! grep -Fxq "$abi_holds" /etc/pacman.conf; then
  sed -i --follow-symlinks "/^\[options\]$/a $abi_holds" /etc/pacman.conf
fi

# Our pinned Hyprland has no misc:bell_sound: Omarchy setting it put a config error bar on the desktop.
sed -i --follow-symlinks '/^ *bell_sound = /d' "$O/default/hypr/looknfeel.lua"

# Guard both entry points. The idle launcher must check before it opens a terminal.
screensaver_guard='if [[ ${ANDROMARCHY:-} == 1 ]]; then artwork=$HOME/.config/omarchy/branding/screensaver.txt; command -v ttfx >/dev/null && [[ -f $artwork && -r $artwork && -s $artwork ]] || exit 0; fi'
patch_command omarchy-launch-screensaver "$screensaver_guard"
patch_command omarchy-screensaver "$screensaver_guard"

# Touch events do not produce terminal input. Listen for the Android surface
# to send a wake byte while this screensaver owns the pipe.
for saver in "$O/bin/omarchy-screensaver" /usr/bin/omarchy-screensaver; do
  if [ -f "$saver" ] && grep -Fq 'if read -n1 -t 1 || ! screensaver_in_focus; then' "$saver"; then
    sed -i --follow-symlinks '
/^wait_for_terminal_resize$/a\
if [[ ${ANDROMARCHY:-} == 1 && -n ${XDG_RUNTIME_DIR:-} ]]; then\
  touch_pipe=$XDG_RUNTIME_DIR/screensaver-touch\
  if [[ -p $touch_pipe ]] || mkfifo -m 600 -- "$touch_pipe"; then\
    exec {touch_fd}<>"$touch_pipe"\
    touch_read_timeout=0.2\
    trap '\''rm -f -- "$touch_pipe"'\'' EXIT\
  fi\
fi
s/if read -n1 -t 1 || ! screensaver_in_focus; then/if read -n1 -t "${touch_read_timeout:-1}" || { [[ -n ${touch_fd:-} ]] \&\& read -t 0 -u "$touch_fd"; } || ! screensaver_in_focus; then/
' "$saver"
  fi
done

# The app's display (Hyprland output ANDROMARCHY-1) is the built-in panel: Omarchy recognises one by its connector name
# (eDP/LVDS/DSI), e.g. for the brightness keys and the monitor panel's slider.
grep -rl 'eDP|LVDS|DSI)' "$O"/bin "$O"/shell | xargs -r sed -i --follow-symlinks 's/(eDP|LVDS|DSI)/(eDP|LVDS|DSI|ANDROMARCHY)/g'
grep -rl 'DSI|ANLAND)' "$O"/bin "$O"/shell | xargs -r sed -i --follow-symlinks 's/(eDP|LVDS|DSI|ANLAND)/(eDP|LVDS|DSI|ANDROMARCHY)/g' # the output's former name

# First run (omarchy-provision-first-run, each login until every step succeeds): its user units are hardware ones
# (Bluetooth agent, sleep lock, monitor recovery, fcitx5, crash watch); enabling them here always failed, so
# first-run retried, and its welcome notifications piled up, at every start. Nothing to enable.
printf '#!/bin/bash\n# Android/Andromarchy: no hardware user units to enable (see omarchy-android-patches)\nexit 0\n' \
  > "$O/install/user/first-run/enable-user-units.sh"
# Its welcome notification also points to the Android apps.
grep -q 'Mobile Apps: your Android apps' "$O/install/user/first-run/welcome.sh" ||
  sed -i --follow-symlinks 's|Super + Space for Omarchy Menu\.'"'"'|Super + Space for Omarchy Menu.\\nApps > Mobile Apps: your Android apps.'"'"'|' \
    "$O/install/user/first-run/welcome.sh"

# Apps menu: submenus (Mobile Apps, written by the app as apps.mobile) before the applications; Omarchy sorts the
# whole list alphabetically.
grep -q 'Andromarchy: submenus first' "$O"/shell/plugins/menu/Menu.qml ||
  sed -i --follow-symlinks '/if (active === "apps") {/{n;s|$|\n          if ((a.kind === "app") !== (b.kind === "app")) return a.kind === "app" ? 1 : -1 // Andromarchy: submenus first|}' \
    "$O"/shell/plugins/menu/Menu.qml

# DNS provider (network panel): no NetworkManager/systemd-resolved here; the rootfs's /etc/resolv.conf is written
# directly (/usr/local/share/andromarchy/omarchy-dns). Omarchy's own kept as omarchy-dns.orig.
dns=/usr/local/share/andromarchy/omarchy-dns
for path in "$O/bin/omarchy-dns" /usr/bin/omarchy-dns; do
  if [ -f "$path" ] && ! cmp -s "$dns" "$path"; then
    target=$(readlink -f "$path") || continue
    cp -p "$target" "$target.orig"
    install -m 755 "$dns" "$target"
  fi
done

exit 0
