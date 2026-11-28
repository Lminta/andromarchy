#!/bin/bash
# /opt/lotfix/first-session.sh (Hyprland autostart, once): the part of Omarchy's first run that needs the running
# session (D-Bus for dconf, the notification daemon): install/user/first-run/{gnome-theme,gtk-primary-paste,welcome}.
/opt/lotfix/setup-software-store >"${XDG_RUNTIME_DIR:-/tmp}/software-store.log" 2>&1 &
if [[ -f /opt/lotfix/omarchy-iso && -x /usr/bin/mise ]]; then
  # The lazy npm-backed tools need Node installed before their first launch.
  (
    if ! MISE_OFFLINE=true mise where node >/dev/null 2>&1; then
      mise install node
    fi
    /opt/lotfix/repair-mise-shims
  ) >"${XDG_RUNTIME_DIR:-/tmp}/mise-setup.log" 2>&1 &
fi
mark=/root/.local/state/andromarchy/first-session.done
[ -f "$mark" ] && exit 0
sleep 5 # the shell's notification service comes up with the bar
# The on-screen keyboard's bar icon (Squeekboard, omarchy/squeekboard/plugin): enabling needs the running shell.
# Wait for it; if it never comes, stop here without the mark: the next session tries again (a shell that failed to
# start left a new install without the keyboard's icon for good).
for i in $(seq 60); do pgrep -x quickshell >/dev/null && break; sleep 1; done
OMARCHY_PATH=/usr/share/omarchy /usr/share/omarchy/bin/omarchy-plugin-enable andromarchy.squeekboard || exit 1
gsettings set org.gnome.desktop.interface gtk-theme "Adwaita-dark"
gsettings set org.gnome.desktop.interface color-scheme "prefer-dark"
gsettings set org.gnome.desktop.interface icon-theme "Yaru-blue"
gsettings set org.gnome.desktop.interface gtk-enable-primary-paste true
# (the welcome notification is Omarchy's own first run's: install-omarchy-android.sh adds the Mobile Apps line)
mkdir -p "${mark%/*}" && touch "$mark"
