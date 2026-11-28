#!/bin/bash
# Install and initialize the user software store independently of desktop setup.
set -euo pipefail
state="$HOME/.local/state/andromarchy/software-store.done"
[[ ! -f $state ]] || exit 0
exec 9>"$XDG_RUNTIME_DIR/software-store.lock"
flock -n 9 || exit 0

if ! pacman -Q flatpak gnome-software >/dev/null 2>&1; then
    # The stock ISO has neither package. Use its configured signing keys and
    # repositories. Leave system upgrades to the user's Omarchy updater.
    if [[ ! -s /var/lib/pacman/sync/extra.db ]]; then
        /opt/lotfix/fakeroot-run env SYSTEMD_OFFLINE=1 pacman -Sy --noconfirm
    fi
    /opt/lotfix/fakeroot-run env SYSTEMD_OFFLINE=1 pacman -S --needed --noconfirm flatpak gnome-software
fi

data=${XDG_DATA_HOME:-"$HOME/.local/share"}/flatpak
repo=$data/repo
# Older APKs could create repo/tmp before Flatpak was installed. Initialize
# that empty directory in place, preserving initialized repositories.
if [[ -d $repo/tmp && ! -e $repo/config && ! -e $repo/objects && ! -e $repo/refs ]]; then
    ostree --repo="$repo" init --mode=bare-user-only
fi
flatpak --user remote-add --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
mkdir -p "$repo/tmp" "$data"/exports/share/{applications,icons,bin}
# Flatpak apps use the guest Mesa through Andromarchy's existing bridge.
flatpak --user mask 'org.freedesktop.Platform.GL.*'
flatpak --user mask 'org.freedesktop.Platform.GL32.*'
language=${LANG%%[_.@]*}
languages=en
if [[ $language =~ ^[a-z]{2,3}$ && $language != en ]]; then
    languages="$language;en"
fi
flatpak --user config --set languages "$languages"
mkdir -p "${state%/*}"
touch "$state"
