#!/bin/bash
# Complete the official ARM64 image's first boot inside Andromarchy.
set -euo pipefail
export OMARCHY_PATH=/usr/share/omarchy
export PATH="$OMARCHY_PATH/bin:$PATH"
templates="$OMARCHY_PATH/default/pacman/aarch64"
cp "$templates/pacman-stable.conf" /etc/pacman.conf
cp "$templates/mirrorlist-stable" /etc/pacman.d/mirrorlist
mkdir -p /etc/pacman.d/hooks
ln -sfn /dev/null /etc/pacman.d/hooks/90-mkinitcpio-install.hook
ln -sfn /dev/null /etc/pacman.d/hooks/60-mkinitcpio-remove.hook

omarchy-android-patches
/opt/lotfix/install-command-shims
/opt/lotfix/first-boot.sh
if [[ ! -f $HOME/.bashrc ]]; then
  printf '%s\n' 'source /usr/share/omarchy/default/bash/rc' > "$HOME/.bashrc"
fi
xdg-user-dirs-update

# This is a fresh package image. Existing migrations are already reflected
# in the packaged configuration. Future Omarchy packages bring new ones.
state="$HOME/.local/state/omarchy/migrations"
mkdir -p "$state" "$HOME/.config/omarchy/themes"
for migration in "$OMARCHY_PATH"/migrations/*.sh; do
  [[ ! -f $migration ]] || touch "$state/${migration##*/}"
done

if [[ ! -e "$HOME/.local/state/omarchy/current/theme" ]]; then
  OMARCHY_THEME_HEADLESS=1 omarchy-theme-set "Tokyo Night"
fi

# Initialize fresh package signing state, using the keyrings shipped on the
# official ISO. Subsequent keyring refreshes are handled by Omarchy.
/opt/lotfix/fakeroot-run env SYSTEMD_OFFLINE=1 pacman-key --init
/opt/lotfix/fakeroot-run env SYSTEMD_OFFLINE=1 pacman-key --populate

/opt/lotfix/fix-abs-needed.sh --all
andromarchy-protect save -q
pacman -Q omarchy hyprland aquamarine
Hyprland --version
