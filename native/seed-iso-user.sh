#!/bin/bash
# Import the ARM-independent account defaults missing from the ISO's base home.
set -euo pipefail
state="$HOME/.local/state/andromarchy/iso-user-defaults.done"
[[ ! -f $state ]] || exit 0

cd /etc/skel
defaults=(.bash_profile .bashrc .bash_logout .config/omarchy/branding .local/share/nautilus-python/extensions)
# Keep an existing Neovim configuration as a unit. Mason's preinstalled tools
# include x86 binaries, so let Mason install native tools on demand.
if [[ ! -e $HOME/.config/nvim/init.vim ]] &&
    { [[ ! -f $HOME/.config/nvim/init.lua ]] || cmp -s .config/nvim/init.lua "$HOME/.config/nvim/init.lua"; }; then
    defaults+=(.config/nvim .local/share/nvim/lazy)
fi
for entry in "${defaults[@]}"; do
    [[ ! -e $entry ]] || cp -a --no-preserve=ownership --update=none --parents -- "$entry" "$HOME/"
done
mkdir -p "${state%/*}"
touch "$state"
