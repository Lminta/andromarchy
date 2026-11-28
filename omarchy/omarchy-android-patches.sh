#!/bin/bash
# /usr/local/bin/omarchy-android-patches: configure the Omarchy checkout in /usr/share/omarchy for Android.
# Run by install-omarchy-android.sh and available through the post-update hook. Idempotent.
O=${OMARCHY_PATH:-/usr/share/omarchy}
[ -d "$O/bin" ] || exit 0

# A clone made on Windows has CRLF line endings, which break every omarchy-* script.
grep -rlIZ $'\r' "$O" | xargs -0 -r sed -i --follow-symlinks 's/\r$//' || true

# Older Andromarchy images use an Arch package update. ISO installs have
# Omarchy's own signed repository and follow its package and migration flow.
if [ -f /opt/lotfix/omarchy-iso ]; then
  patch_update() {
    local file line=$2
    for file in "$O/bin/$1" "/usr/bin/$1"; do
      if [ -f "$file" ] && ! grep -Fxq "$line" "$file"; then
        sed -i --follow-symlinks "1a $line" "$file"
      fi
    done
  }
  patch_update omarchy-update 'if [[ ${ANDROMARCHY:-} == 1 && ${1:-} == --check ]]; then exec /usr/local/bin/andromarchy-update --check; fi'
  patch_update omarchy-update-pacman 'if [[ ${ANDROMARCHY:-} == 1 ]]; then export SYSTEMD_OFFLINE=1; fi'
  # Android's SessionService holds a wake lock, and the guest has no PC
  # boot chain or Btrfs snapshots after it is restored to Android storage.
  patch_update omarchy-update-stay-awake 'if [[ ${ANDROMARCHY:-} == 1 ]]; then exit 0; fi'
  patch_update omarchy-update-boot 'if [[ ${ANDROMARCHY:-} == 1 ]]; then exit 0; fi'
  patch_update omarchy-update-restart 'if [[ ${ANDROMARCHY:-} == 1 && ${1:-} == --reboot-only ]]; then exit 0; fi'
  patch_update omarchy-snapshot 'if [[ ${ANDROMARCHY:-} == 1 && ${1:-} == create ]]; then exit 127; fi'

  # The guest sandbox is the Android app UID. Pacman's Linux sandbox and
  # mount-table space check cannot run under that UID.
  grep -qxF DisableSandbox /etc/pacman.conf ||
    sed -i --follow-symlinks '/^\[options\]$/a DisableSandbox' /etc/pacman.conf
  sed -i --follow-symlinks 's/^CheckSpace$/#CheckSpace/' /etc/pacman.conf
  abi_holds='IgnorePkg = hyprland aquamarine hyprtoolkit hyprland-guiutils hyprgraphics hyprutils hyprlang hyprcursor hyprwire libjxl'
else
  abi_holds='IgnorePkg = hyprtoolkit hyprland-guiutils hyprgraphics libjxl'
fi
if [ ! -f /opt/lotfix/omarchy-iso ] && [ -f "$O/bin/omarchy-update" ] &&
    ! grep -qF 'exec /usr/local/bin/andromarchy-update' "$O/bin/omarchy-update"; then
  sed -i --follow-symlinks '1a if [[ ${ANDROMARCHY:-} == 1 ]]; then exec /usr/local/bin/andromarchy-update "$@"; fi' "$O/bin/omarchy-update"
fi

# Keep the dependencies of the patched Aquamarine/Hyprland stack on compatible
# ABIs. Revisit this set when rebuilding the compositor against newer libraries.
if ! grep -Fxq "$abi_holds" /etc/pacman.conf; then
  sed -i --follow-symlinks "/^\[options\]$/a $abi_holds" /etc/pacman.conf
fi

# Our pinned Hyprland has no misc:bell_sound: Omarchy setting it put a config error bar on the desktop.
sed -i --follow-symlinks '/^ *bell_sound = /d' "$O/default/hypr/looknfeel.lua"

# ttfx comes from the x86-only Omarchy repo; without it the screensaver loops on "command not found"...
if [ -f "$O/bin/omarchy-screensaver" ] && ! grep -q 'command -v ttfx >/dev/null || exit_screensaver' "$O/bin/omarchy-screensaver"; then
  sed -i --follow-symlinks '/^trap exit_screensaver/a command -v ttfx >/dev/null || exit_screensaver' "$O/bin/omarchy-screensaver"
fi
# ...and the idle service's launcher would still open its full-screen terminal for that instant exit: a black blink
# every idle period. Don't launch it at all.
grep -q 'command -v ttfx >/dev/null || exit 0' "$O/bin/omarchy-launch-screensaver" ||
  sed -i --follow-symlinks '0,/^pgrep -f .\[o\]rg.omarchy.screensaver/s//# Android\/ARM: no ttfx, no screensaver (its window opened and closed at once: a black blink)\ncommand -v ttfx >\/dev\/null || exit 0\n&/' \
    "$O/bin/omarchy-launch-screensaver"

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
