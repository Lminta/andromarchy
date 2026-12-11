#!/bin/bash
# Builds aquamarine (Andromarchy backend) and Hyprland (our patches) natively on an aarch64 Arch: on the tablet
# through "proot-distro login archlinux" (the no-proot runtime cannot run gcc yet: posix_spawn), in minutes
# instead of hours of qemu on a PC. Installs nothing on the running system: everything goes to a staging
# tree, packed as lotfix-hyprland-aarch64.tar.zst, which build-rootfs.sh unpacks into the rootfs.
# Usage (as root in Arch): build-hyprland.sh PATCHES_DIR OUT_DIR
set -euo pipefail
AQUAMARINE_TAG=v0.16.0
HYPRLAND_TAG=v0.57.2
HYPRGRASS_COMMIT=50e166017adc294c0c780c123022deebe99a4b05
# The ISO's Omarchy package revisions add changes beyond the upstream tags.
OMARCHY_HYPRLAND_COMMIT=4e9be95155ace2bf0154e1eb295a98eb263809cb
OMARCHY_AQUAMARINE_COMMIT=26e8ca9b3d9b181c77f0062b825a446f9290f6e4
P=${1:?patches dir}
OUT=${2:?out dir}
W=/tmp/lotfix-hl
S=$W/stage

$(command -v sudo) pacman -S --noconfirm --needed git curl patch cmake meson ninja gcc pkgconf hyprwayland-scanner \
  hyprland-protocols wayland-protocols glaze glslang glm cli11 \
  hwdata libdisplay-info libinput seatd pixman zstd
rm -rf "$W" && mkdir -p "$W" "$OUT"

apply_omarchy_patches() {
  local package=$1 source=$2 revision=$3 file
  shift 3
  for file in "$@"; do
    curl -fsSL "https://raw.githubusercontent.com/omacom/omarchy-pkgs/$revision/pkgbuilds/$package/$file" \
      -o "$W/$file"
    patch -d "$source" -p1 --fuzz=0 --no-backup-if-mismatch -i "$W/$file"
  done
}

git clone -q --depth 1 -b $AQUAMARINE_TAG https://github.com/hyprwm/aquamarine $W/aquamarine
for patch in "$P"/aquamarine/*.patch; do git -C "$W/aquamarine" apply "$patch"; done
apply_omarchy_patches aquamarine "$W/aquamarine" "$OMARCHY_AQUAMARINE_COMMIT" \
  0001-drm-re-read-possible-CRTCs-when-rescanning-connectors.patch \
  0004-drm-reconnect-an-output-whose-connector-gained-modes.patch \
  aq-ctm-none-is-identity.patch aq-splash-adopt.patch aq-hdr-none-stays-none.patch \
  drm-skip-modifiers-already-in-the-plane-format-list.patch aquamarine-0001-gbm-egl-fallback.patch
cmake -S $W/aquamarine -B $W/aquamarine/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=OFF
DESTDIR=$S ninja -C $W/aquamarine/build install

# Hyprland must compile and link against OUR aquamarine (staging), not Arch's in /usr.
git clone -q --recursive --depth 1 -b $HYPRLAND_TAG https://github.com/hyprwm/Hyprland $W/Hyprland
for patch in "$P"/hyprland/*.patch; do git -C "$W/Hyprland" apply "$patch"; done
apply_omarchy_patches hyprland "$W/Hyprland" "$OMARCHY_HYPRLAND_COMMIT" \
  nvidia-egl-teardown.patch wl-output-global-grace.patch monitor-rule-vrr.patch \
  held-pointer-without-keyboard-focus.patch hypr-monitor-added-zoom.patch \
  hypr-startup-hold.patch hypr-startup-cursor.patch modeless-monitor-blur-refresh.patch
sed -i -e '/find_package.glaze/s/7\.\.\.<8 //' "$W/Hyprland"/{,hyprpm/,start/}CMakeLists.txt
# --define-prefix: the staged aquamarine.pc resolves to $S/usr instead of /usr (Arch's copy).
PKG_CONFIG_PATH=$S/usr/lib/pkgconfig PKG_CONFIG="pkgconf --define-prefix" \
  cmake -S $W/Hyprland -B $W/Hyprland/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_PREFIX_PATH=$S/usr -DCMAKE_SKIP_RPATH=ON
ninja -C $W/Hyprland/build
DESTDIR=$S ninja -C $W/Hyprland/build install

git clone -q https://github.com/horriblename/hyprgrass "$W/hyprgrass"
git -C "$W/hyprgrass" checkout -q "$HYPRGRASS_COMMIT"
git -C "$W/hyprgrass" submodule update --init
mkdir -p "$W/pkgconfig"
sed "s|^prefix=/usr/include$|prefix=$S/usr/include|" "$S/usr/share/pkgconfig/hyprland.pc" > "$W/pkgconfig/hyprland.pc"
PKG_CONFIG_PATH="$W/pkgconfig:${PKG_CONFIG_PATH:-}" \
  meson setup "$W/hyprgrass/build" "$W/hyprgrass" -Dbuildtype=release
meson compile -C "$W/hyprgrass/build"
install -Dm755 "$W/hyprgrass/build/src/libhyprgrass.so" "$S/usr/lib/hyprland-plugins/libhyprgrass.so"

printf 'aquamarine %s\nhyprland %s\n' $AQUAMARINE_TAG $HYPRLAND_TAG > $S/usr/share/lotfix-hyprland-version
tar --numeric-owner -C $S -I 'zstd -T0 -19' -cf "$OUT/lotfix-hyprland-aarch64.tar.zst" .
echo "built $OUT/lotfix-hyprland-aarch64.tar.zst"
